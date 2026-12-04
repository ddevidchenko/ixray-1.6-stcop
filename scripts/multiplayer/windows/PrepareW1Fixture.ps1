#Requires -Version 7.4
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string] $EditorRoot,
    [Parameter(Mandatory)][string] $GameDataRoot,
    [Parameter(Mandatory)][string] $NavigationPacker,
    [ValidatePattern('^[a-z0-9_-]{1,63}$')][string] $Map = 'w1_arena',
    [ValidatePattern('^[a-zA-Z0-9._-]{1,31}$')][string] $MapVersion = '1.0',
    [string] $MaterialFile,
    [string] $LadderSource,
    [switch] $AutoLadders,
    [switch] $StalkerGameplay,
    [string] $BakedNodes,
    [single] $BakeCellSize,
    [ValidateSet('10', '11', '13')][int] $BakeGridVersion = 11,
    [string] $AnnotationSource
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Read-W1Chunks {
    param([IO.BinaryReader] $Reader, [long] $End, [string] $Context)

    $Stream = $Reader.BaseStream
    while ($Stream.Position -lt $End) {
        if ($End - $Stream.Position -lt 8) { throw "Truncated chunk header in $Context." }
        $Header = $Reader.ReadUInt32()
        $Size = $Reader.ReadUInt32()
        $Offset = $Stream.Position
        if ($Size -gt $End - $Offset) { throw "Truncated chunk body in $Context." }
        [pscustomobject] @{
            Id = $Header -band 0x7fffffff
            Compressed = ($Header -band 0x80000000u) -ne 0
            Offset = $Offset
            Size = $Size
        }
        $Stream.Position = $Offset + $Size
    }
}

function Find-W1Chunk {
    param([object[]] $Chunks, [uint32] $Id, [string] $Name)

    $MatchingChunks = @($Chunks | Where-Object Id -EQ $Id)
    if ($MatchingChunks.Count -ne 1 -or $MatchingChunks[0].Size -eq 0 -or $MatchingChunks[0].Compressed) {
        throw "$Name needs one nonempty, uncompressed chunk $Id."
    }
    return $MatchingChunks[0]
}

function Get-W1RespawnCount {
    param([string] $Path)

    $Reader = [IO.BinaryReader]::new([IO.File]::OpenRead($Path))
    try {
        $Chunks = @(Read-W1Chunks $Reader $Reader.BaseStream.Length 'level.game')
        # POINT_BASE + ptRPoint from xrServerEntities/LevelGameDef.h.
        $Points = Find-W1Chunk $Chunks 0x2000 'level.game (respawn points)'
        $Reader.BaseStream.Position = $Points.Offset
        $Records = @(Read-W1Chunks $Reader ($Points.Offset + $Points.Size) 'level.game respawn points')
        $Positions = [System.Collections.Generic.HashSet[System.ValueTuple[single,single,single]]]::new()
        for ($Index = 0; $Index -lt $Records.Count; ++$Index) {
            $Record = $Records[$Index]
            if ($Record.Id -ne $Index) { throw 'level.game respawn points must be numbered consecutively from zero.' }
            if ($Record.Compressed -or $Record.Size -lt 28) { throw 'Truncated or compressed respawn point in level.game.' }
            $Reader.BaseStream.Position = $Record.Offset
            $X = $Reader.ReadSingle()
            $Y = $Reader.ReadSingle()
            $Z = $Reader.ReadSingle()
            $Reader.BaseStream.Position = $Record.Offset + 24
            $Team = $Reader.ReadByte()
            $Kind = $Reader.ReadByte()
            $Mode = $Reader.ReadUInt16()
            if ($Team -eq 0 -and $Kind -eq 0 -and ($Mode -band 2) -ne 0 -and
                [single]::IsFinite($X) -and [single]::IsFinite($Y) -and [single]::IsFinite($Z)) {
                $null = $Positions.Add([System.ValueTuple[single,single,single]]::new($X, $Y, $Z))
            }
        }
        if ($Positions.Count -lt 2) { throw 'W1 needs two distinct team-0 Actor Spawn points with deathmatch enabled.' }
        return $Positions.Count
    }
    finally { $Reader.Dispose() }
}

$Source = Join-Path (Resolve-Path -LiteralPath $EditorRoot).Path "gamedata/levels/$Map"
$Parent = Join-Path (Resolve-Path -LiteralPath $GameDataRoot).Path 'gamedata/levels'
$Target = Join-Path $Parent $Map
if (Test-Path -LiteralPath $Target) { throw "The staged map already exists at $Target. Use a fresh runtime copy for a new bake." }

if (($AutoLadders -and $LadderSource) -or ($BakedNodes -and ($AutoLadders -or $LadderSource))) {
    throw 'Choose either -AutoLadders, -LadderSource or -BakedNodes.'
}
if ($BakedNodes) {
    if (![single]::IsFinite($BakeCellSize) -or $BakeCellSize -le 0) { throw 'Provide a finite positive -BakeCellSize with -BakedNodes.' }
    $BakedNodes = (Get-Item -LiteralPath $BakedNodes).FullName
    if ($AnnotationSource) { $AnnotationSource = (Get-Item -LiteralPath $AnnotationSource).FullName }
}
elseif ($AnnotationSource -or $PSBoundParameters.ContainsKey('BakeCellSize') -or $PSBoundParameters.ContainsKey('BakeGridVersion')) {
    throw 'Use -BakedNodes with -BakeCellSize, -BakeGridVersion or -AnnotationSource.'
}

$RequiredFiles = @('level', 'level.ltx', 'level.geom', 'level.cform', 'level.game')
if (!$BakedNodes -or $AnnotationSource) { $RequiredFiles += 'level.ai' }
if ($StalkerGameplay) { $RequiredFiles += 'level.spawn' }
foreach ($Name in $RequiredFiles) {
    $File = Get-Item -LiteralPath (Join-Path $Source $Name) -ErrorAction SilentlyContinue
    if ($File -isnot [IO.FileInfo] -or $File.Length -eq 0) { throw "Missing or empty $Name in $Source. Finish the editor/compiler steps first." }
}
$Packer = (Get-Item -LiteralPath $NavigationPacker).FullName
if (!$MaterialFile) {
    $MaterialFile = Join-Path $GameDataRoot 'gamedata/gamemtl.xr'
}
$Materials = Get-Item -LiteralPath $MaterialFile -ErrorAction SilentlyContinue
if ($Materials -isnot [IO.FileInfo] -or !$Materials.Length) {
    throw "Provide the matching gamemtl.xr used by the game and SDK. Missing or empty file at $MaterialFile."
}
if ($LadderSource) {
    $LadderSource = (Get-Item -LiteralPath $LadderSource).FullName
}

$null = New-Item -ItemType Directory -Path $Parent -Force
$Pending = Join-Path $Parent ('.w1-' + [guid]::NewGuid().ToString('N'))
$null = New-Item -ItemType Directory -Path $Pending
try {
    Get-ChildItem -LiteralPath $Source -File | Where-Object {
        if ($BakedNodes -and $_.Name -eq 'level.ai') { return $false }
        $_.Name -eq 'level' -or $_.Name -like 'lmap#*.dds' -or $_.Name -match '^level_\d+\.cform$' -or
        ($_.Name -like 'level.*' -and $_.Name -notin 'level.navlinks', 'level.navstance' -and
            ($_.Name -ne 'level.spawn' -or $LadderSource -or $AutoLadders -or $StalkerGameplay -or $AnnotationSource))
    } | ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $Pending }

    $SpawnCount = Get-W1RespawnCount (Join-Path $Pending 'level.game')
    $PackArgs = @($Pending, $Materials.FullName, $Map, $MapVersion)
    if ($LadderSource) { $PackArgs += $LadderSource }
    if ($AutoLadders) { $PackArgs += '--extract-ladders' }
    if ($BakedNodes) {
        $Guid = [Guid]::NewGuid().ToByteArray()
        $GuidLow = [BitConverter]::ToUInt64($Guid, 0).ToString('x')
        $GuidHigh = [BitConverter]::ToUInt64($Guid, 8).ToString('x')
        $CellSize = $BakeCellSize.ToString('R', [Globalization.CultureInfo]::InvariantCulture)
        $PackArgs = @('--bake-package') + $PackArgs + @($BakedNodes, $BakeGridVersion, $CellSize, $GuidLow, $GuidHigh)
        if ($AnnotationSource) { $PackArgs += @((Join-Path $Source 'level.ai'), $AnnotationSource) }
    }
    $PSNativeCommandUseErrorActionPreference = $false
    $PackLog = Join-Path $Pending 'w1-ladders.txt'
    $PackOutput = & $Packer @PackArgs 2>$PackLog
    if ($LASTEXITCODE -ne 0) {
        $Details = Get-Content -LiteralPath $PackLog -Tail 12 -ErrorAction SilentlyContinue
        throw "Navigation packaging failed for $Map. $PackOutput $Details"
    }
    if (!$AutoLadders) { Remove-Item -LiteralPath $PackLog }

    $MaterialHash = (Get-FileHash -LiteralPath $Materials.FullName -Algorithm SHA256).Hash
    if ($PackOutput -cne $MaterialHash.ToLowerInvariant()) {
        throw "gamemtl.xr changed during navigation packaging for $Map. Retry with the matching file."
    }

    $Files = @(Get-ChildItem -LiteralPath $Pending -File | Sort-Object Name | ForEach-Object {
        [ordered] @{ name = $_.Name; sha256 = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash }
    })
    [ordered] @{
        map = $Map
        mapVersion = $MapVersion
        deathmatchSpawnCount = $SpawnCount
        materials = [ordered] @{ name = 'gamemtl.xr'; sha256 = $MaterialHash }
        files = $Files
    } |
        ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $Pending 'w1-fixture.json') -Encoding utf8
    [IO.Directory]::Move($Pending, $Target)
}
finally {
    if (Test-Path -LiteralPath $Pending) { Remove-Item -LiteralPath $Pending -Force -Recurse }
}
Write-Output (Join-Path $Target 'w1-fixture.json')
