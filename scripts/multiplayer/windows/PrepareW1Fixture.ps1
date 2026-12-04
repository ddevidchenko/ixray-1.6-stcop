#Requires -Version 7.4
[CmdletBinding()]
param(
    [Parameter(Mandatory)][Alias('CookedRoot')][string] $EditorRoot,
    [Parameter(Mandatory)][string] $GameDataRoot,
    [Parameter(Mandatory)][string] $NavigationPacker,
    [ValidatePattern('^[a-z0-9_-]{1,63}$')][string] $Map = 'w1_arena',
    [ValidatePattern('^[a-zA-Z0-9._-]{1,31}$')][string] $MapVersion = '1.0',
    [string] $MaterialFile,
    [string] $LadderSource,
    [switch] $AutoLadders,
    [switch] $StalkerGameplay,
    [switch] $StockBotMap,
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

function Get-W1DeathmatchStarts {
    param([string] $Path)

    $Reader = [IO.BinaryReader]::new([IO.File]::OpenRead($Path))
    try {
        $Chunks = @(Read-W1Chunks $Reader $Reader.BaseStream.Length 'level.game')
        # POINT_BASE + ptRPoint from xrServerEntities/LevelGameDef.h.
        $Points = Find-W1Chunk $Chunks 0x2000 'level.game (respawn points)'
        $Reader.BaseStream.Position = $Points.Offset
        $Records = @(Read-W1Chunks $Reader ($Points.Offset + $Points.Size) 'level.game respawn points')
        $Positions = [System.Collections.Generic.HashSet[System.ValueTuple[single,single,single]]]::new()
        $Starts = [System.Collections.Generic.List[object]]::new()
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
                if ($Positions.Add([System.ValueTuple[single,single,single]]::new($X, $Y, $Z))) {
                    $Starts.Add([pscustomobject] @{ X = $X; Y = $Y; Z = $Z })
                }
            }
        }
        if ($Positions.Count -lt 2) { throw 'W1 needs two distinct team-0 Actor Spawn points with deathmatch enabled.' }
        return $Starts.ToArray()
    }
    finally { $Reader.Dispose() }
}

function Set-StockDeathmatchUsage {
    param([string] $Path, [string] $Version)

    # Latin1 round-trips the bytes in an existing LTX, including regional encodings.
    $Encoding = [Text.Encoding]::Latin1
    $Text = $Encoding.GetString([IO.File]::ReadAllBytes($Path))
    $Eol = if ($Text.Contains("`r`n")) { "`r`n" } else { "`n" }
    $SectionPattern = '(?m)^(?:\xEF\xBB\xBF)?[ \t]*\[(?<name>[^\]\r\n]+)\][^\r\n]*'
    $Sections = @([regex]::Matches($Text, $SectionPattern) | Where-Object { $_.Groups['name'].Value -ieq 'map_usage' })
    if ($Sections.Count -gt 1) { throw 'Stock level.ltx contains duplicate map_usage sections.' }
    if ($Sections.Count -eq 0) {
        $Text += "${Eol}[map_usage]${Eol}ver=$Version${Eol}deathmatch${Eol}"
    }
    else {
        $End = $Sections[0].Index + $Sections[0].Length
        $Rest = $Text.Substring($End)
        $Next = [regex]::Match($Rest, $SectionPattern)
        $Usage = if ($Next.Success) { $Rest.Substring(0, $Next.Index) } else { $Rest }
        $Existing = [regex]::Match($Usage, '(?im)^[ 	]*ver[ 	]*=[ 	]*"?([^"\s;]+)')
        if ($Existing.Success -and $Existing.Groups[1].Value -cne $Version) {
            throw "Stock level.ltx map version $($Existing.Groups[1].Value) differs from preset version $Version."
        }
        $Add = ''
        if (!$Existing.Success) { $Add += "${Eol}ver=$Version" }
        if ($Usage -notmatch '(?im)^[ \t]*deathmatch[ \t]*(?:[=;][^\r\n]*)?\r?$') { $Add += "${Eol}deathmatch" }
        if ($Add) { $Text = $Text.Insert($End, $Add + $Eol) }
    }
    [IO.File]::WriteAllBytes($Path, $Encoding.GetBytes($Text))
}

function New-StockWalkRecipe {
    param([hashtable] $Preset, [object[]] $Starts, [string] $Directory, [string] $Materials, [string] $Packer, [string] $Map)

    $X = $Starts.X | Measure-Object -Minimum -Maximum
    $Y = $Starts.Y | Measure-Object -Minimum -Maximum
    $Z = $Starts.Z | Measure-Object -Minimum -Maximum
    $Pad = $Preset.HorizontalPadding
    $Recipe = Join-Path $Directory '.stock-walk-nodes.txt'
    $Culture = [Globalization.CultureInfo]::InvariantCulture
    $Number = { param($Value) ([single] $Value).ToString('R', $Culture) }
    $GeneratorArgs = @(& $Number $Preset.CellSize; & $Number $Preset.HeightTolerance)
    $GeneratorArgs += '--bounds'
    foreach ($Value in (($X.Minimum - $Pad), ($Y.Minimum - $Preset.BelowStarts), ($Z.Minimum - $Pad),
                        ($X.Maximum + $Pad), ($Y.Maximum + $Preset.AboveStarts), ($Z.Maximum + $Pad))) {
        $GeneratorArgs += & $Number $Value
    }
    $GeneratorArgs += @('--standing'; & $Number $Preset.StandingHalfWidth; & $Number $Preset.StandingHeight; & $Number $Preset.MaxSlope)
    $GeneratorArgs += @('--steps'; & $Number $Preset.MaxStep; & $Number $Preset.MaxStep)
    $Seed = $Starts[0]
    $GeneratorArgs += @('--seed'; & $Number $Seed.X; & $Number $Seed.Y; & $Number $Seed.Z)
    foreach ($Start in $Starts) {
        $GeneratorArgs += @('--require'; & $Number $Start.X; & $Number $Start.Y; & $Number $Start.Z)
    }
    $Output = & $Packer --generate-walk-grid $Directory $Materials $Recipe @GeneratorArgs 2>&1
    if ($LASTEXITCODE -ne 0) { throw "Stock walk-grid generation failed for $Map. $($Output -join ' ')" }
    return $Recipe
}

$StockPreset = $null
if ($StockBotMap) {
    if (!$PSBoundParameters.ContainsKey('Map')) { $Map = 'mp_atp' }
    $PresetPath = Join-Path $PSScriptRoot "bot-map-presets/$Map.psd1"
    if (!(Test-Path -LiteralPath $PresetPath -PathType Leaf)) { throw "No stock bot-map preset is available for $Map." }
    $StockPreset = Import-PowerShellDataFile -LiteralPath $PresetPath
    if ($PSBoundParameters.ContainsKey('MapVersion') -and $MapVersion -cne $StockPreset.MapVersion) {
        throw "The $Map preset is for version $($StockPreset.MapVersion)."
    }
    $MapVersion = $StockPreset.MapVersion
    if ($LadderSource -or $AutoLadders -or $StalkerGameplay -or $BakedNodes -or $AnnotationSource -or
        $PSBoundParameters.ContainsKey('BakeCellSize') -or $PSBoundParameters.ContainsKey('BakeGridVersion')) {
        throw 'Stock bot-map preparation uses its preset without manual bake or spawn switches.'
    }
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
if ((!$BakedNodes -and !$StockBotMap) -or $AnnotationSource) { $RequiredFiles += 'level.ai' }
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
        if (($BakedNodes -or $StockBotMap) -and $_.Name -eq 'level.ai') { return $false }
        $_.Name -eq 'level' -or $_.Name -like 'lmap#*.dds' -or $_.Name -match '^level_\d+\.cform$' -or
        ($_.Name -like 'level.*' -and $_.Name -notin 'level.navlinks', 'level.navstance' -and
            ($_.Name -ne 'level.spawn' -or $LadderSource -or $AutoLadders -or $StalkerGameplay -or $AnnotationSource -or $StockBotMap))
    } | ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $Pending }

    $Starts = @(Get-W1DeathmatchStarts (Join-Path $Pending 'level.game'))
    $PSNativeCommandUseErrorActionPreference = $false
    $StockMaterialHash = $null
    if ($StockBotMap) {
        Set-StockDeathmatchUsage (Join-Path $Pending 'level.ltx') $MapVersion
        $StockMaterialHash = (Get-FileHash -LiteralPath $Materials.FullName).Hash
        $BakedNodes = New-StockWalkRecipe $StockPreset $Starts $Pending $Materials.FullName $Packer $Map
        $BakeCellSize = [single] $StockPreset.CellSize
    }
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
    $PackLog = Join-Path $Pending 'w1-ladders.txt'
    $PackOutput = & $Packer @PackArgs 2>$PackLog
    if ($LASTEXITCODE -ne 0) {
        $Details = Get-Content -LiteralPath $PackLog -Tail 12 -ErrorAction SilentlyContinue
        throw "Navigation packaging failed for $Map. $PackOutput $Details"
    }
    if (!$AutoLadders) { Remove-Item -LiteralPath $PackLog }
    if ($StockBotMap) { Remove-Item -LiteralPath $BakedNodes -Force }

    $MaterialHash = (Get-FileHash -LiteralPath $Materials.FullName -Algorithm SHA256).Hash
    if ($PackOutput -cne $MaterialHash.ToLowerInvariant() -or ($StockMaterialHash -and $StockMaterialHash -cne $MaterialHash)) {
        throw "gamemtl.xr changed during navigation packaging for $Map. Retry with the matching file."
    }

    $Files = @(Get-ChildItem -LiteralPath $Pending -File | Sort-Object Name | ForEach-Object {
        [ordered] @{ name = $_.Name; sha256 = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash }
    })
    [ordered] @{
        map = $Map
        mapVersion = $MapVersion
        deathmatchSpawnCount = $Starts.Count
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
