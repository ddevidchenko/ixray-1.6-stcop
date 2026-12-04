#Requires -Version 7.4
param([Parameter(Mandatory)][string] $NavigationPacker)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$Prepare = Join-Path $PSScriptRoot '../../../../scripts/multiplayer/windows/PrepareW1Fixture.ps1'
$Temp = Join-Path ([IO.Path]::GetTempPath()) ('w1-fixture-' + [guid]::NewGuid().ToString('N'))
$Editor = Join-Path $Temp 'editor'
$Game = Join-Path $Temp 'game'
$Source = Join-Path $Editor 'gamedata/levels/w1_arena'
$Target = Join-Path $Game 'gamedata/levels/w1_arena'
$Failures = [System.Collections.Generic.List[string]]::new()
$Materials = Join-Path $Game 'gamedata/gamemtl.xr'
$LinkSource = Join-Path $Temp 'ladder-source.txt'
$Inputs = @{ EditorRoot = $Editor; GameDataRoot = $Game; NavigationPacker = $NavigationPacker }

function Assert-Result([bool] $Condition, [string] $Description) {
    if (!$Condition) { $Failures.Add($Description) }
}

function ConvertTo-Chunk([uint32] $Id, [byte[]] $Body) {
    return ,([byte[]] ([BitConverter]::GetBytes($Id) + [BitConverter]::GetBytes([uint32] $Body.Length) + $Body))
}

function Set-RespawnPoints([byte] $SecondTeam, [uint16] $SecondMode, [float] $SecondX, [uint32] $SecondId = 1) {
    # The record is six floats, one byte each for team and spawn kind, a u16 mode and a NUL.
    $First = [byte[]]::new(29)
    $First[26] = 2
    $Second = [byte[]] $First.Clone()
    [BitConverter]::GetBytes($SecondX).CopyTo($Second, 0)
    $Second[24] = $SecondTeam
    [BitConverter]::GetBytes($SecondMode).CopyTo($Second, 26)
    $Records = (ConvertTo-Chunk 0 $First) + (ConvertTo-Chunk $SecondId $Second)
    [IO.File]::WriteAllBytes((Join-Path $Source 'level.game'), (ConvertTo-Chunk 0x2000 $Records))
}

function Assert-Rejected([string] $Text) {
    $ErrorText = ''
    try { $null = & $Prepare @Inputs }
    catch { $ErrorText = $_.Exception.Message }
    Assert-Result ($ErrorText -like "*$Text*") "Expected an error containing '$Text', received '$ErrorText'."
    Assert-Result (!(Test-Path -LiteralPath $Target)) 'Rejected source should leave no destination map.'
    if (Test-Path -LiteralPath $Target) { Remove-Item -LiteralPath $Target -Recurse }
    $Parent = Split-Path -Parent $Target
    if (Test-Path -LiteralPath $Parent) {
        Assert-Result (@(Get-ChildItem -LiteralPath $Parent -Filter '.w1-*' -Force).Count -eq 0) 'Failed packaging must clean the temporary directory.'
    }
}

try {
    $null = New-Item -ItemType Directory -Path $Source, (Split-Path -Parent $Materials) -Force
    foreach ($Name in 'level', 'level.ltx', 'level.geom', 'level.cform', 'level.ai', 'level.spawn', 'level_0.cform', 'level_1.cform', 'lmap#1_1.dds', 'build.prj') {
        [IO.File]::WriteAllBytes((Join-Path $Source $Name), [byte[]] (1, 2, 3))
    }
    $SpawnPath = Join-Path $Source 'alife.spawn'
    Set-RespawnPoints 0 2 12
    $GridPath = Join-Path $Source 'level.ai'
    Remove-Item -LiteralPath $GridPath
    Assert-Rejected 'level.ai'
    [IO.File]::WriteAllBytes($GridPath, [byte[]] (1, 2, 3))
    [IO.File]::WriteAllBytes($Materials, [byte[]] (7, 8, 9))
    Assert-Rejected 'level.ai'

    $Grid = [byte[]]::new(56 + 24 * 2)
    $Grid[0] = 11
    $Grid[4] = 2
    [BitConverter]::GetBytes([single] 1).CopyTo($Grid, 8)
    [BitConverter]::GetBytes([single] 1).CopyTo($Grid, 12)
    $Grid[40] = 0x42
    $Grid[48] = 0xAB
    [IO.File]::WriteAllBytes($GridPath, $Grid)

    $Collision = [byte[]]::new(40)
    $Collision[0] = 5
    $Collision[36] = 2
    [IO.File]::WriteAllBytes((Join-Path $Source 'level.cform'), $Collision)
    $Part = Join-Path $Source 'level_1.cform'
    Remove-Item -LiteralPath $Part
    Assert-Rejected 'level_1.cform'
    [IO.File]::WriteAllBytes($Part, [byte[]] (21, 22, 23))
    Remove-Item -LiteralPath $Materials
    Assert-Rejected 'gamemtl.xr'
    [IO.File]::WriteAllBytes($Materials, [byte[]] (7, 8, 9))

    $PartialPacker = Join-Path $Temp 'partial-packer.ps1'
    @'
[IO.File]::WriteAllText((Join-Path $args[0] 'level.navlinks'), 'partial output')
exit 7
'@ | Set-Content -LiteralPath $PartialPacker -Encoding ascii
    $Inputs.NavigationPacker = $PartialPacker
    Assert-Rejected 'Navigation packaging failed'
    $Inputs.NavigationPacker = $NavigationPacker

    Set-RespawnPoints 1 2 12
    Assert-Rejected 'two distinct team-0'
    Set-RespawnPoints 0 4 12
    Assert-Rejected 'two distinct team-0'
    Set-RespawnPoints 0 2 0
    Assert-Rejected 'two distinct team-0'

    Set-RespawnPoints 0 2 12 2
    Assert-Rejected 'numbered consecutively'

    Set-RespawnPoints 0 2 12
    [IO.File]::WriteAllBytes($SpawnPath, [byte[]] (5))
    $null = & $Prepare @Inputs
    Assert-Result (!(Test-Path -LiteralPath (Join-Path $Target 'alife.spawn'))) 'An old ALife package stays in the editor folder.'
    Assert-Result (Test-Path -LiteralPath (Join-Path $Target 'level_1.cform')) 'Split collision data belongs in the staged map.'
    Assert-Result (Test-Path -LiteralPath (Join-Path $Target 'lmap#1_1.dds')) 'The compiler lightmaps belong in the staged map.'
    Assert-Result (!(Test-Path -LiteralPath (Join-Path $Target 'level.spawn'))) 'Compiler actor and graph anchors must stay in the SDK.'
    Assert-Result (!(Test-Path -LiteralPath (Join-Path $Target 'build.prj'))) 'Compiler inputs must stay in the SDK.'
    Assert-Result (Test-Path -LiteralPath (Join-Path $Source 'level.spawn')) 'Staging preserves the editor output.'
    $ReportPath = Join-Path $Target 'w1-fixture.json'
    Assert-Result (Test-Path -LiteralPath $ReportPath) 'The fixture contains a hash report.'
    if (Test-Path -LiteralPath $ReportPath) {
        $Report = Get-Content -Raw -LiteralPath $ReportPath | ConvertFrom-Json
        $File = @($Report.files | Where-Object name -CEQ 'level.ai')
        Assert-Result ($Report.map -ceq 'w1_arena' -and $Report.deathmatchSpawnCount -eq 2 -and $File.Count -eq 1 -and
            $File[0].sha256 -ceq (Get-FileHash -LiteralPath $GridPath -Algorithm SHA256).Hash) 'Report identifies the map, spawns and staged file bytes.'
    }

    $ErrorText = ''
    try { $null = & $Prepare @Inputs }
    catch { $ErrorText = $_.Exception.Message }
    Assert-Result ($ErrorText -like '*already exists*') 'Preparing again refuses to replace a staged map.'
    $PackagePath = Join-Path $Target 'level.navlinks'
    Assert-Result (Test-Path -LiteralPath $PackagePath) 'A walk-only fixture still has a navigation package.'
    if (Test-Path -LiteralPath $PackagePath) {
        $Package = Get-Content -Raw -LiteralPath $PackagePath
        Assert-Result ($Package.Contains("level.spawn -`n")) 'The walk-only package records that level.spawn was deliberately omitted.'
        Assert-Result ($Package.Contains("parts 2`n")) 'The package binds the exact native collision part count.'
        Assert-Result ($Package.Contains((Get-FileHash -LiteralPath $Materials -Algorithm SHA256).Hash.ToLowerInvariant())) 'Staging binds the material file.'
        $Before = (Get-FileHash -LiteralPath $PackagePath -Algorithm SHA256).Hash
        try { $null = & $Prepare @Inputs } catch {}
        Assert-Result ((Get-FileHash -LiteralPath $PackagePath -Algorithm SHA256).Hash -ceq $Before) 'A failed replacement leaves the previous package intact.'
    }

    Remove-Item -LiteralPath $Target -Recurse
    $Inputs.StalkerGameplay = $true
    $Cooked = Join-Path $Source 'level.spawn'
    [IO.File]::WriteAllBytes($Cooked, [byte[]]::new(0))
    Assert-Rejected 'Missing or empty level.spawn'
    [IO.File]::WriteAllBytes($Cooked, [byte[]] (1, 2, 3))
    try { $null = & $Prepare @Inputs }
    catch { Assert-Result $false "Gameplay staging must publish the cooked spawn: $($_.Exception.Message)" }
    if (Test-Path -LiteralPath $Target) {
        $CookedHash = (Get-FileHash -LiteralPath $Cooked).Hash
        $GameplayManifest = Get-Content -Raw -LiteralPath (Join-Path $Target 'w1-fixture.json') | ConvertFrom-Json
        $StagedSpawn = @($GameplayManifest.files | Where-Object name -ceq 'level.spawn')
        Assert-Result ($StagedSpawn.Count -eq 1 -and $StagedSpawn[0].sha256 -ceq $CookedHash) 'The gameplay manifest names and hashes the exact spawn bytes.'
        $GameplayPackage = Get-Content -Raw -LiteralPath (Join-Path $Target 'level.navlinks')
        Assert-Result ($GameplayPackage.Contains("level.spawn $($CookedHash.ToLowerInvariant())")) 'The navigation package binds the gameplay spawn bytes.'
        Remove-Item -LiteralPath $Target -Recurse
    }
    $Inputs.Remove('StalkerGameplay')
    $Inputs.LadderSource = $LinkSource
    Set-Content -LiteralPath $LinkSource -Encoding ascii -Value 'arena_ladders 1 43 ab', 'clmbl#0 up 0 1 2'
    Assert-Rejected 'GUID'
    Set-Content -LiteralPath $LinkSource -Encoding ascii -Value 'arena_ladders 1 42 ab', 'clmbl#0 up 0 2 2'
    Assert-Rejected 'traversal'
    Set-Content -LiteralPath $LinkSource -Encoding ascii -Value 'arena_ladders 1 42 ab', 'clmbl#0 up 0 1 2'
    $null = & $Prepare @Inputs
    Assert-Result (Test-Path -LiteralPath (Join-Path $Target 'level.spawn')) 'A ladder fixture publishes the cooked spawn bytes.'
    $Report = Get-Content -Raw -LiteralPath (Join-Path $Target 'w1-fixture.json') | ConvertFrom-Json
    Assert-Result ($Report.mapVersion -ceq '1.0' -and @($Report.files | Where-Object name -ceq 'level.navlinks').Count -eq 1) 'The deployment manifest records the version and package digest.'
    Assert-Result ($Report.materials.sha256 -ceq (Get-FileHash -LiteralPath $Materials -Algorithm SHA256).Hash) 'The deployment manifest records the material digest.'

    Remove-Item -LiteralPath $Target -Recurse
    $Inputs.AutoLadders = $true
    Assert-Rejected 'Choose either'
    $Inputs.Remove('LadderSource')
    Assert-Rejected 'level.spawn'

    # One editor-style ladder named clmbl#0, with a planar box spanning Y=0 to Y=4.
    $Packet = [Convert]::FromHexString('0100636c696d61626c655f6f626a65637400636c6d626c23300000000000000000000040000000000000000000000000000000000000ffffffffffff20008700020000000000ffff6000000000000000000000000000000000000000000000000000000000010100000000000000000000000000000000000000400000000000000000000000006666e63e0000000000000000000000006d6174657269616c735c6c616464657200')
    $CookedSpawn = Join-Path $Source 'level.spawn'
    [IO.File]::WriteAllBytes($CookedSpawn, (ConvertTo-Chunk 0 $Packet))

    # Four version-13 nodes in two XZ cells. Each floor has its own pair of directed links.
    $AutoGrid = [byte[]]::new(56 + 25 * 4)
    $Grid[0..55].CopyTo($AutoGrid, 0)
    $AutoGrid[0] = 13
    $AutoGrid[4] = 4
    [BitConverter]::GetBytes([single] 4).CopyTo($AutoGrid, 12)
    [BitConverter]::GetBytes([single] 3).CopyTo($AutoGrid, 28)
    [BitConverter]::GetBytes([single] 4).CopyTo($AutoGrid, 32)
    for ($Index = 0; $Index -lt 4; ++$Index) {
        $Offset = 56 + 25 * $Index
        [byte[]]::new(13).CopyTo($AutoGrid, $Offset)
        [array]::Fill($AutoGrid, [byte] 255, $Offset + 3, 10)
        $AutoGrid[$Offset + 3] = 252
        $AutoGrid[$Offset] = ($Index + 2) % 4
        $AutoGrid[$Offset + 19] = if ($Index -lt 2) { 1 } else { 2 }
        if ($Index % 2) { [BitConverter]::GetBytes([uint16] 65535).CopyTo($AutoGrid, $Offset + 23) }
    }
    [IO.File]::WriteAllBytes($GridPath, $AutoGrid)

    $BeforeAudit = (Get-FileHash -LiteralPath $GridPath).Hash
    $Audit = & $NavigationPacker --check-walk-grid $GridPath 0.25 --seed 1 0 0 --require 2 0 0 2>&1
    Assert-Result ($LASTEXITCODE -eq 0 -and $Audit -ccontains 'required[0] node=2 reachable') "The audit command reaches the required point on the seed floor. Output: $($Audit -join ', ')"
    $Audit = & $NavigationPacker --check-walk-grid $GridPath 0.25 --seed 1 0 0 --require 2 4 0 --require 2 0 0 --exclude 2 2>&1
    Assert-Result ($LASTEXITCODE -eq 1 -and $Audit -ccontains 'required[0] node=3 unreachable' -and
        $Audit -ccontains 'required[1] node=2 excluded') "The audit reports a different floor and an excluded destination distinctly. Output: $($Audit -join ', ')"
    $Audit = & $NavigationPacker --check-walk-grid $GridPath 0.25 --require 2 0 0 2>&1
    Assert-Result ($LASTEXITCODE -eq 1 -and ($Audit -join "`n") -cmatch 'at least one --seed') 'An audit with no seed fails explicitly.'
    Assert-Result ((Get-FileHash -LiteralPath $GridPath).Hash -ceq $BeforeAudit) 'The walk-grid audit preserves the original compiled grid.'

    $BakeSource = Join-Path $Temp 'baked-nodes.txt'
    $Candidate = Join-Path $Temp 'candidate-level.ai'
    $BakedNodes = @'
arena_baked_nodes 1 42 27 aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa
2 0 0 126 4660 22136 - - - -
1 4 0 126 0 0 - - - -
1 0 0 126 0 0 - - 0 -
'@
    [IO.File]::WriteAllText($BakeSource, $BakedNodes)
    $Bake = & $NavigationPacker --write-walk-grid $BakeSource $Candidate 11 1 43 27 2>&1
    $WroteGrid = $LASTEXITCODE -eq 0 -and (Test-Path -LiteralPath $Candidate)
    Assert-Result $WroteGrid "The native writer publishes a candidate grid. Output: $($Bake -join ', ')"
    if ($WroteGrid) {
        $CandidateHash = (Get-FileHash -LiteralPath $Candidate).Hash.ToLowerInvariant()
        Assert-Result ($Bake[0] -ceq "grid 43 27 $CandidateHash" -and
            ($Bake[1..3] -join ',') -ceq '0 2,1 0,2 1') 'The writer reports the new GUID, exact hash and each source-to-output node ID.'
        $Audit = & $NavigationPacker --check-walk-grid $Candidate 0.25 --seed 1 0 0 --require 2 0 0 2>&1
        Assert-Result ($LASTEXITCODE -eq 0 -and $Audit -ccontains 'required[0] node=2 reachable') 'The regular audit reads the new native grid and follows a remapped walking link.'
        $null = & $NavigationPacker --write-walk-grid $BakeSource $Candidate 11 1 44 27 2>&1
        Assert-Result ($LASTEXITCODE -eq 1 -and (Get-FileHash -LiteralPath $Candidate).Hash.ToLowerInvariant() -ceq $CandidateHash) 'The writer preserves an existing candidate.'
    }
    $RejectedCandidate = Join-Path $Temp 'rejected-level.ai'
    $Bake = & $NavigationPacker --write-walk-grid $BakeSource $RejectedCandidate 11 1 42 27 2>&1
    Assert-Result ($LASTEXITCODE -eq 1 -and ($Bake -join " ") -cmatch 'fresh' -and
        !(Test-Path -LiteralPath $RejectedCandidate)) 'A stale GUID publishes no candidate.'
    [IO.File]::WriteAllText($BakeSource, $BakedNodes.Replace('126 0 0 - - 0 -', '126 0 0 - - 0oops -'))
    $Bake = & $NavigationPacker --write-walk-grid $BakeSource $RejectedCandidate 11 1 43 27 2>&1
    Assert-Result ($LASTEXITCODE -eq 1 -and ($Bake -join " ") -cmatch ':4:' -and
        !(Test-Path -LiteralPath $RejectedCandidate)) 'Malformed node fields identify the source line and publish no candidate.'
    [IO.File]::WriteAllText($BakeSource, $BakedNodes.Replace('126 0 0 - - 0 -', '126 0 0 - - 4294967295 -'))
    $Bake = & $NavigationPacker --write-walk-grid $BakeSource $RejectedCandidate 11 1 43 27 2>&1
    Assert-Result ($LASTEXITCODE -eq 1 -and ($Bake -join " ") -cmatch ':4:' -and
        !(Test-Path -LiteralPath $RejectedCandidate)) 'The text format reserves a dash for a missing slot and rejects an out-of-range numeric ID.'

    $CoverDir = Join-Path $Temp 'cover'
    $null = New-Item -ItemType Directory -Path $CoverDir
    $CoverForm = Join-Path $CoverDir 'level.cform'
    $CoverMaterials = Join-Path $CoverDir 'gamemtl.xr'
    $OpaqueGrid = Join-Path $CoverDir 'covered-level.ai'
    $SplitGrid = Join-Path $CoverDir 'split-level.ai'
    $MaterialMain = [BitConverter]::GetBytes([uint32] 205) + [Text.Encoding]::ASCII.GetBytes("wall`0")
    $Material = (ConvertTo-Chunk 0x1000 $MaterialMain) + (ConvertTo-Chunk 0x1001 ([BitConverter]::GetBytes([uint32] 0x80))) +
        (ConvertTo-Chunk 0x1002 ([byte[]]::new(20))) + (ConvertTo-Chunk 0x1003 ([byte[]]::new(16)))
    $MaterialLibrary = (ConvertTo-Chunk 0x1000 ([BitConverter]::GetBytes([uint16] 1))) +
        (ConvertTo-Chunk 0x1001 ([byte[]]::new(8))) + (ConvertTo-Chunk 0x1002 (ConvertTo-Chunk 0 $Material))
    [IO.File]::WriteAllBytes($CoverMaterials, $MaterialLibrary)
    $WallStream = [IO.MemoryStream]::new()
    $WallWriter = [IO.BinaryWriter]::new($WallStream)
    try {
        $WallWriter.Write([uint32] 4)
        $WallWriter.Write([uint32] 4)
        $WallWriter.Write([uint32] 2)
        $WallWriter.Write([byte[]]::new(24))
        foreach ($Coordinate in 2,0,-40, 2,1,-40, 2,1,40, 2,0,40) { $WallWriter.Write([single] $Coordinate) }
        foreach ($Field in 0,1,2,205, 0,2,3,205) { $WallWriter.Write([uint32] $Field) }
        $Wall = $WallStream.ToArray()
    }
    finally { $WallWriter.Dispose() }
    [IO.File]::WriteAllBytes($CoverForm, $Wall)
    [IO.File]::WriteAllText($BakeSource, $BakedNodes)
    $CoverOutput = & $NavigationPacker --write-walk-grid $BakeSource $OpaqueGrid 11 1 43 27 --bake-cover $CoverDir $CoverMaterials 2>&1
    $WroteCover = $LASTEXITCODE -eq 0 -and (Test-Path -LiteralPath $OpaqueGrid)
    Assert-Result $WroteCover "The packer bakes cover as it writes the native grid. Output: $($CoverOutput -join ', ')"
    if ($WroteCover) {
        $GridData = [IO.File]::ReadAllBytes($OpaqueGrid)
        Assert-Result ([BitConverter]::ToUInt16($GridData, 93) -eq 0xffff -and [BitConverter]::ToUInt16($GridData, 95) -eq 0x808f -and
            [BitConverter]::ToUInt16($GridData, 97) -eq 126 -and ($CoverOutput[1..3] -join ',') -ceq '0 2,1 0,2 1') 'Native high and low exposure land on the correct sorted node with its plane and remap.'
        $Audit = & $NavigationPacker --check-walk-grid $OpaqueGrid 0.25 --seed 1 0 0 --require 2 0 0 2>&1
        Assert-Result ($LASTEXITCODE -eq 0 -and $Audit -ccontains 'required[0] node=2 reachable') 'Baking cover leaves native walking links intact.'
    }
    [byte[]] $WallSplit = $Wall[0..35] + 2,0,0,0
    $WallSplit[0] = 5
    [byte[]] $WallPartHeader = $Wall[0..35]
    $WallPartHeader[0] = 6
    $WallPartHeader[4] = 2
    $WallPartHeader[8] = 1
    [IO.File]::WriteAllBytes($CoverForm, $WallSplit)
    [IO.File]::WriteAllBytes((Join-Path $CoverDir 'level_0.cform'), ($WallPartHeader + $Wall[36..59] + $Wall[84..99]))
    [IO.File]::WriteAllBytes((Join-Path $CoverDir 'level_1.cform'), ($WallPartHeader + $Wall[60..83] + $Wall[100..115]))
    $null = & $NavigationPacker --write-walk-grid $BakeSource $SplitGrid 11 1 43 27 --bake-cover $CoverDir $CoverMaterials 2>&1
    $WroteSplit = $LASTEXITCODE -eq 0 -and (Test-Path -LiteralPath $SplitGrid)
    Assert-Result ($WroteCover -and $WroteSplit -and (Get-FileHash -LiteralPath $OpaqueGrid).Hash -ceq
        (Get-FileHash -LiteralPath $SplitGrid).Hash) 'Regular and split collision produce identical baked native bytes.'
    [byte[]] $TranslucentLibrary = $MaterialLibrary.Clone()
    # Visual transparency is the third float in the final 16-byte factors chunk.
    [BitConverter]::GetBytes([single] 0.5).CopyTo($TranslucentLibrary, $TranslucentLibrary.Length - 8)
    [IO.File]::WriteAllBytes($CoverMaterials, $TranslucentLibrary)
    $GlassGrid = Join-Path $CoverDir 'glass-level.ai'
    $CoverOutput = & $NavigationPacker --write-walk-grid $BakeSource $GlassGrid 11 1 44 27 --bake-cover $CoverDir $CoverMaterials 2>&1
    $WroteGlass = $LASTEXITCODE -eq 0 -and (Test-Path -LiteralPath $GlassGrid)
    Assert-Result $WroteGlass "The material-aware bake accepts a translucent wall. Output: $($CoverOutput -join ', ')"
    if ($WroteGlass) {
        $GridData = [IO.File]::ReadAllBytes($GlassGrid)
        Assert-Result ([BitConverter]::ToUInt16($GridData, 93) -eq 0xffff -and [BitConverter]::ToUInt16($GridData, 95) -eq 0xb8bf) 'The packer propagates the library visibility factor through to the native low cover word.'
    }
    [IO.File]::WriteAllBytes($CoverMaterials, $MaterialLibrary[0..8])
    $BadCover = Join-Path $CoverDir 'rejected-level.ai'
    $CoverOutput = & $NavigationPacker --write-walk-grid $BakeSource $BadCover 11 1 43 27 --bake-cover $CoverDir $CoverMaterials 2>&1
    Assert-Result ($LASTEXITCODE -eq 1 -and ($CoverOutput -join " ").Contains($CoverMaterials) -and
        !(Test-Path -LiteralPath $BadCover)) 'A corrupt material library identifies its input and creates no grid.'

    # Vanilla collision contains a floor triangle beneath each landing.
    $Stream = [IO.MemoryStream]::new()
    $Writer = [IO.BinaryWriter]::new($Stream)
    try {
        $Writer.Write([uint32] 4)
        $Writer.Write([uint32] 6)
        $Writer.Write([uint32] 2)
        $Writer.Write([byte[]]::new(24))
        foreach ($Coordinate in -2,0,-3, -2,0,3, 5,0,0, -2,4,-3, -2,4,3, 5,4,0) { $Writer.Write([single] $Coordinate) }
        foreach ($Index in 0,1,2,0, 3,4,5,0) { $Writer.Write([uint32] $Index) }
        [IO.File]::WriteAllBytes((Join-Path $Source 'level.cform'), $Stream.ToArray())
    }
    finally { $Writer.Dispose() }

    $AnnotationPath = Join-Path $Temp 'arena annotations.txt'
    $GridHash = (Get-FileHash -LiteralPath $GridPath).Hash.ToLowerInvariant()
    @"
arena_annotations 1
map w1_arena 1.0 stalker-v1
grid 42 ab $GridHash
bounds -2 -1 -3 5 6 3
link ladder clmbl#0 up 0 1 4.5
link ladder clmbl#0 down 1 0 4.5
area cover east_cover 1.5 -0.5 -0.5 2.5 0.5 0.5 2
area avoid upper_risk 0.5 3.5 -0.5 2.5 4.5 0.5
"@ | Set-Content -LiteralPath $AnnotationPath -Encoding utf8NoBOM
    $Audit = & $NavigationPacker --check-annotations $Source w1_arena 1.0 $AnnotationPath 2>&1
    Assert-Result ($LASTEXITCODE -eq 0 -and $Audit -ccontains 'annotations valid: links=2 areas=2') "The CLI validates the exact ladder and tactical areas. Output: $($Audit -join ', ')"
    $WalkOnly = & $NavigationPacker --check-walk-grid $GridPath 0.25 --seed 1 0 0 --require 2 4 0 2>&1
    Assert-Result ($LASTEXITCODE -eq 1 -and $WalkOnly -ccontains 'required[0] node=3 unreachable') 'A validated action link cannot become a native walking edge.'
    $Audit = & $NavigationPacker --check-annotations $Source w1_arena 1.1 $AnnotationPath 2>&1
    Assert-Result ($LASTEXITCODE -eq 1 -and ($Audit -join "`n") -cmatch ':2: .*map or version') 'The CLI rejects mismatched map identity before staging.'

    $MainForm = Join-Path $Source 'level.cform'
    $Regular = [IO.File]::ReadAllBytes($MainForm)
    [byte[]] $MissingSupport = $Regular[0..123]
    $MissingSupport[8] = 1
    [IO.File]::WriteAllBytes($MainForm, $MissingSupport)
    $Audit = & $NavigationPacker --check-annotations $Source w1_arena 1.0 $AnnotationPath 2>&1
    Assert-Result ($LASTEXITCODE -eq 1 -and ($Audit -join "`n") -cmatch ':5: .*upper landing blocked or unsupported') 'The CLI rejects an authored ladder with no upper static support.'
    [IO.File]::WriteAllBytes($MainForm, $Regular)
    Assert-Result (!(Test-Path -LiteralPath (Join-Path $Source 'level.navlinks')) -and (Get-FileHash -LiteralPath $GridPath).Hash -ceq $BeforeAudit) 'Validation is read-only and leaves native walking adjacency alone.'

    # Keep the source ID order while moving the two supporting nodes into an earlier XZ cell.
    $TypedSource = Get-Content -Raw -LiteralPath $AnnotationPath
    $TypedBake = @"
arena_baked_nodes 1 42 ab $GridHash
1 0 0 126 0 0 2 - - -
1 4 0 126 0 0 3 - - -
0 0 0 126 0 0 0 - - -
0 4 0 126 0 0 1 - - -
"@
    $TypedAnnotations = $TypedSource.Replace('area cover east_cover 1.5 -0.5 -0.5 2.5 0.5 0.5 2', 'area cover lower_cover 0.5 -0.5 -0.5 3.5 0.5 0.5 0')
    $TypedPath = Join-Path $Temp 'rebake annotations.txt'
    [IO.File]::WriteAllText($BakeSource, $TypedBake)
    [IO.File]::WriteAllText($TypedPath, $TypedAnnotations)
    $DefaultMain = [BitConverter]::GetBytes([uint32] 0) + [Text.Encoding]::ASCII.GetBytes("default`0")
    $DefaultMaterial = (ConvertTo-Chunk 0x1000 $DefaultMain) + (ConvertTo-Chunk 0x1001 ([byte[]]::new(4))) +
        (ConvertTo-Chunk 0x1002 ([byte[]]::new(20))) + (ConvertTo-Chunk 0x1003 ([byte[]]::new(16)))
    $BakeMaterials = (ConvertTo-Chunk 0x1000 ([BitConverter]::GetBytes([uint16] 1))) +
        (ConvertTo-Chunk 0x1001 ([byte[]]::new(8))) + (ConvertTo-Chunk 0x1002 (ConvertTo-Chunk 0 $DefaultMaterial))
    [IO.File]::WriteAllBytes($Materials, $BakeMaterials)
    $Inputs.BakedNodes = $BakeSource
    $Inputs.BakeCellSize = 1
    $Inputs.AnnotationSource = $TypedPath
    Assert-Rejected 'Choose either'
    $Inputs.Remove('AutoLadders')

    $OtherGrid = [byte[]] $AutoGrid.Clone()
    $OtherGrid[73] = 126
    [IO.File]::WriteAllBytes($GridPath, $OtherGrid)
    Assert-Rejected 'grid GUID or SHA-256'
    [IO.File]::WriteAllBytes($GridPath, $AutoGrid)
    [IO.File]::WriteAllText($BakeSource, $TypedBake + "`n3 0 0 126 0 0 - - - -")
    Assert-Rejected 'source node count'
    [IO.File]::WriteAllText($BakeSource, $TypedBake)
    [IO.File]::WriteAllText($TypedPath, $TypedSource)
    Assert-Rejected 'rebaked annotations'
    [IO.File]::WriteAllText($TypedPath, $TypedAnnotations.Replace('area avoid upper_risk 0.5 3.5 -0.5 2.5 4.5 0.5', 'area avoid upper_risk 0.5 3.5 -0.5 3.5 4.5 0.5'))
    [IO.File]::WriteAllText($BakeSource, $TypedBake.Replace('1 0 0 126', '3 0 0 126'))
    Assert-Rejected 'lower walk node'
    [IO.File]::WriteAllText($BakeSource, $TypedBake)
    [IO.File]::WriteAllText($TypedPath, $TypedAnnotations)
    try { $null = & $Prepare @Inputs }
    catch { Assert-Result $false "Baked annotations did not stage: $($_.Exception.Message)" }
    if (Test-Path -LiteralPath $Target) {
        $BakedGridPath = Join-Path $Target 'level.ai'
        $Native = [IO.File]::ReadAllBytes($BakedGridPath)
        $BakedHash = (Get-FileHash -LiteralPath $BakedGridPath).Hash.ToLowerInvariant()
        $GuidStamp = "$([BitConverter]::ToUInt64($Native, 40).ToString('x')) $([BitConverter]::ToUInt64($Native, 48).ToString('x'))"
        $TypedPackage = Get-Content -Raw -LiteralPath (Join-Path $Target 'level.navlinks')
        $PublishedAnnotations = Join-Path $Target 'w1-annotations.txt'
        $Remapped = Get-Content -Raw -LiteralPath $PublishedAnnotations
        Assert-Result ($GuidStamp -cne '42 ab' -and $BakedHash -cne $GridHash -and
            $TypedPackage.Contains("level.ai $BakedHash`n") -and $TypedPackage.Contains("arena_ladders 1 $GuidStamp`n") -and
            $TypedPackage.Contains("clmbl#0 up 2 3 4.5`n") -and $TypedPackage.Contains("clmbl#0 down 3 2 4.5`n")) 'The runtime payload binds both remapped ladder directions and their exact baked grid.'
        Assert-Result (!$TypedPackage.Contains('lower_cover') -and $Remapped.Contains("grid $GuidStamp $BakedHash`n") -and
            $Remapped.Contains("area cover lower_cover 0.5 -0.5 -0.5 3.5 0.5 0.5 2`n")) 'The staged authoring artifact carries the new stamp and tactical anchor.'
        Assert-Result ([BitConverter]::ToUInt32($Native, 0) -eq 11 -and [BitConverter]::ToUInt16($Native, 69) -eq 0xffff -and
            (Get-FileHash -LiteralPath $GridPath).Hash -ceq $BeforeAudit) 'The staged grid is freshly cover-baked and the editor grid is preserved.'
        $BakedReport = Get-Content -Raw -LiteralPath (Join-Path $Target 'w1-fixture.json') | ConvertFrom-Json
        foreach ($Name in 'level.ai', 'level.navlinks', 'level.spawn', 'w1-annotations.txt') {
            $Stamp = @($BakedReport.files | Where-Object name -ceq $Name)
            Assert-Result ($Stamp.Count -eq 1 -and $Stamp[0].sha256 -ceq (Get-FileHash -LiteralPath (Join-Path $Target $Name)).Hash) "The deployment manifest records the exact $Name bytes."
        }
        $Audit = & $NavigationPacker --check-annotations $Target w1_arena 1.0 $PublishedAnnotations 2>&1
        Assert-Result ($LASTEXITCODE -eq 0 -and $Audit -ccontains 'annotations valid: links=2 areas=2') 'The remapped authoring file validates against the packaged native grid.'
        $WalkOnly = & $NavigationPacker --check-walk-grid $BakedGridPath 0.25 --seed 1 0 0 --require 0 0 0 --require 1 4 0 2>&1
        Assert-Result ($LASTEXITCODE -eq 1 -and $WalkOnly -ccontains 'required[0] node=0 reachable' -and
            $WalkOnly -ccontains 'required[1] node=3 unreachable') 'The baked native graph preserves walk reachability and keeps traversal separate.'
        $Existing = ''
        try { $null = & $Prepare @Inputs } catch { $Existing = $_.Exception.Message }
        Assert-Result ($Existing -like '*staged map already exists*' -and (Get-FileHash -LiteralPath $BakedGridPath).Hash.ToLowerInvariant() -ceq
            $BakedHash) 'A repeated bake preserves the installed pair.'
        Remove-Item -LiteralPath $Target -Recurse
    }
    $TypedStanceBake = @"
arena_baked_nodes 2 42 ab $GridHash
1 0 0 126 0 0 2 - - - both 2 - - -
1 4 0 126 0 0 3 - - - standing - - - -
0 0 0 126 0 0 - - 0 - both - - 0 -
0 4 0 126 0 0 1 - - - standing - - - -
"@
    $InvalidLanding = $TypedStanceBake.Replace('2 - - - both 2 - - -', '- - - - crouching 2 - - -').Replace(
        '- - 0 - both - - 0 -', '- - - - both - - 0 -')
    [IO.File]::WriteAllText($BakeSource, $InvalidLanding)
    Assert-Rejected 'no connected lower walk node'
    [IO.File]::WriteAllText($BakeSource, $TypedStanceBake)
    try { $null = & $Prepare @Inputs }
    catch { Assert-Result $false "Baked stance and ladder data did not stage together: $($_.Exception.Message)" }
    if (Test-Path -LiteralPath $Target) {
        $TypedPackage = Get-Content -Raw -LiteralPath (Join-Path $Target 'level.navlinks')
        $StanceFile = Join-Path $Target 'level.navstance'
        Assert-Result ($TypedPackage.StartsWith("arena_navlinks 3`n") -and (Test-Path -LiteralPath $StanceFile) -and
            $TypedPackage.Contains("clmbl#0 up 2 3 4.5`n") -and $TypedPackage.Contains("clmbl#0 down 3 2 4.5`n")) 'A v3 manifest keeps the remapped authored ladder payload.'
        if (Test-Path -LiteralPath $StanceFile) {
            $Stances = [IO.File]::ReadAllBytes($StanceFile)
            Assert-Result ($Stances.Length -eq 96 -and $Stances[45] -eq 0 -and $Stances[62] -eq 2 -and
                [BitConverter]::ToUInt32($Stances, 63) -eq 0) 'The same native node IDs address the stance records and the ladder endpoints.'
        }
        Remove-Item -LiteralPath $Target -Recurse
    }
    [IO.File]::WriteAllText($BakeSource, $TypedBake)
    # Exercise refusal before the standalone packer can write any part of the output set.
    $ConflictingStage = Join-Path $Temp 'existing-nav'
    $null = New-Item -ItemType Directory -Path $ConflictingStage
    $ExistingPackage = Join-Path $ConflictingStage 'level.navlinks'
    [IO.File]::WriteAllText($ExistingPackage, 'existing package')
    $Refusal = & $NavigationPacker --bake-package $ConflictingStage $Materials w1_arena 1.0 $BakeSource 11 1 43 ab $GridPath $TypedPath 2>&1
    Assert-Result ($LASTEXITCODE -eq 1 -and ($Refusal -join " ") -cmatch 'already exists' -and
        [IO.File]::ReadAllText($ExistingPackage) -ceq 'existing package' -and
        !(Test-Path -LiteralPath (Join-Path $ConflictingStage 'level.ai'))) 'A direct bake cannot overwrite an existing package or leave a partial pair.'

    $SplitBakeInputs = $Inputs.Clone()
    $Inputs.Remove('AnnotationSource')
    [IO.File]::WriteAllText($BakeSource, $TypedBake.Replace("42 ab $GridHash", '0 0 -'))
    Remove-Item -LiteralPath $GridPath
    try { $null = & $Prepare @Inputs }
    catch { Assert-Result $false "A baked walk-only map did not stage: $($_.Exception.Message)" }
    if (Test-Path -LiteralPath $Target) {
        $WalkPackage = Get-Content -Raw -LiteralPath (Join-Path $Target 'level.navlinks')
        Assert-Result ($WalkPackage -cnotmatch '(?m)^clmbl#0 ' -and !(Test-Path -LiteralPath (Join-Path $Target 'level.spawn')) -and
            !(Test-Path -LiteralPath (Join-Path $Target 'w1-annotations.txt'))) 'Walk-only staging can bake without an editor grid or authored traversal.'
        Remove-Item -LiteralPath $Target -Recurse
    }
    [IO.File]::WriteAllBytes($GridPath, $AutoGrid)
    [IO.File]::WriteAllBytes($Materials, [byte[]] (7, 8, 9))
    $Inputs.Remove('BakedNodes')
    $Inputs.Remove('BakeCellSize')
    $Inputs.AutoLadders = $true

    $null = & $Prepare @Inputs
    $AutoPackage = Get-Content -Raw -LiteralPath (Join-Path $Target 'level.navlinks')
    Assert-Result ($AutoPackage -match '(?m)^clmbl#0 up 0 1 [0-9.]+' -and $AutoPackage -match '(?m)^clmbl#0 down 1 0 [0-9.]+') 'Automatic staging publishes both validated ladder directions.'
    Assert-Result ($AutoPackage.Contains((Get-FileHash -LiteralPath $CookedSpawn).Hash.ToLowerInvariant())) 'Automatic links bind the exact spawn bytes that supplied their semantic geometry.'
    Assert-Result (Select-String -Quiet -LiteralPath (Join-Path $Target 'w1-ladders.txt') -Pattern 'clmbl#0.*validated') 'The staged fixture keeps the automatic ladder diagnostics.'

    Remove-Item -LiteralPath $Target -Recurse
    # Split the vertex and face arrays at different positions, as CFormIO does.
    $MainForm = Join-Path $Source 'level.cform'
    $Regular = [IO.File]::ReadAllBytes($MainForm)
    [byte[]] $Split = $Regular[0..35] + 2,0,0,0
    $Split[0] = 5
    [IO.File]::WriteAllBytes($MainForm, $Split)
    [byte[]] $FirstHeader = $Regular[0..35]
    $FirstHeader[0] = 6
    $FirstHeader[4] = 2
    $FirstHeader[8] = 1
    [byte[]] $SecondHeader = $FirstHeader.Clone()
    $SecondHeader[4] = 4
    [IO.File]::WriteAllBytes((Join-Path $Source 'level_0.cform'), ($FirstHeader + $Regular[36..59] + $Regular[108..123]))
    [IO.File]::WriteAllBytes((Join-Path $Source 'level_1.cform'), ($SecondHeader + $Regular[60..107] + $Regular[124..139]))
    try { $null = & $Prepare @Inputs }
    catch { Assert-Result $false "Auto ladders could not read split static collision: $($_.Exception.Message)" }
    if (Test-Path -LiteralPath $Target) {
        $SplitPackage = Get-Content -Raw -LiteralPath (Join-Path $Target 'level.navlinks')
        $RegularLinks = ($AutoPackage -split '\r?\n' -cmatch '^clmbl#0 ') -join "`n"
        $SplitLinks = ($SplitPackage -split '\r?\n' -cmatch '^clmbl#0 ') -join "`n"
        Assert-Result ($SplitLinks -ceq $RegularLinks -and $SplitPackage.Contains("parts 2`n")) 'Regular and split collision produce the same ladder links in the real packer.'
        Remove-Item -LiteralPath $Target -Recurse
    }

    [IO.File]::WriteAllBytes($Materials, $BakeMaterials)
    [IO.File]::WriteAllText($BakeSource, $TypedBake)
    [IO.File]::WriteAllText($TypedPath, ($TypedAnnotations -replace '(?m)^link ladder clmbl#0 down [^\r\n]+\r?\n', ''))
    try { $null = & $Prepare @SplitBakeInputs }
    catch { Assert-Result $false "Baked annotations did not stage with split collision: $($_.Exception.Message)" }
    if (Test-Path -LiteralPath $Target) {
        $SplitBakePackage = Get-Content -Raw -LiteralPath (Join-Path $Target 'level.navlinks')
        Assert-Result ($SplitBakePackage.Contains("parts 2`n") -and $SplitBakePackage.Contains("clmbl#0 up 2 3 4.5`n") -and
            !$SplitBakePackage.Contains('clmbl#0 down')) 'Split collision stages exactly the one authored ladder direction.'
        foreach ($Name in 'level.cform', 'level_0.cform', 'level_1.cform', 'level.spawn', 'level.game', 'gamemtl.xr') {
            $Path = if ($Name -eq 'gamemtl.xr') { $Materials } else { Join-Path $Target $Name }
            $Hash = (Get-FileHash -LiteralPath $Path).Hash.ToLowerInvariant()
            Assert-Result ($SplitBakePackage.Contains("$Name $Hash`n")) "The baked package binds the exact $Name snapshot."
        }
        Remove-Item -LiteralPath $Target -Recurse
    }
    $GeneratedSplit = Join-Path $Temp 'generated-split.txt'
    $GeneratedRegular = Join-Path $Temp 'generated-regular.txt'
    $GeneratedGrid = Join-Path $Temp 'generated-level.ai'
    $GenerationOptions = @(1, 0.25, '--bounds', -1,-1,-1, 3,3,1, '--standing', 0.2,1.8,30, '--seed', 0,0,0)
    $Generated = & $NavigationPacker --generate-walk-grid $Source $Materials $GeneratedSplit @GenerationOptions --require 2 0 0 2>&1
    $SplitReady = $LASTEXITCODE -eq 0 -and (Test-Path -LiteralPath $GeneratedSplit)
    Assert-Result $SplitReady "The real packer generates seeded rows from split CForm. Output: $($Generated -join ', ')"
    [IO.File]::WriteAllBytes($MainForm, $Regular)
    $Generated = & $NavigationPacker --generate-walk-grid $Source $Materials $GeneratedRegular @GenerationOptions --require 2 0 0 2>&1
    $RegularReady = $LASTEXITCODE -eq 0 -and (Test-Path -LiteralPath $GeneratedRegular)
    Assert-Result ($SplitReady -and $RegularReady -and
        (Get-FileHash -LiteralPath $GeneratedSplit).Hash -ceq (Get-FileHash -LiteralPath $GeneratedRegular).Hash) 'Regular and split collision yield identical generated source rows.'
    if ($RegularReady) {
        $null = & $NavigationPacker --write-walk-grid $GeneratedRegular $GeneratedGrid 11 1 43 ab --bake-cover $Source $Materials 2>&1
        Assert-Result ($LASTEXITCODE -eq 0) 'Normal native writing and cover baking consume the generated recipe.'
        $Walk = & $NavigationPacker --check-walk-grid $GeneratedGrid 0.25 --seed 0 0 0 --require 2 0 0 2>&1
        Assert-Result ($LASTEXITCODE -eq 0 -and $Walk -ccontains 'required[0] node=2 reachable') 'The generated floor route survives the native round trip.'
        $GeneratedStage = $Inputs.Clone()
        $GeneratedStage.Remove('AutoLadders')
        $GeneratedStage.BakedNodes = $GeneratedRegular
        $GeneratedStage.BakeCellSize = 1
        try { $null = & $Prepare @GeneratedStage }
        catch { Assert-Result $false "Generated rows did not stage as a walk-only map: $($_.Exception.Message)" }
        if (Test-Path -LiteralPath $Target) {
            $StagedPackage = Get-Content -Raw -LiteralPath (Join-Path $Target 'level.navlinks')
            $StagedHash = (Get-FileHash -LiteralPath (Join-Path $Target 'level.ai')).Hash.ToLowerInvariant()
            Assert-Result ($StagedPackage.Contains("level.ai $StagedHash`n") -and !$StagedPackage.Contains('clmbl#0')) 'W1 installs the generated grid with its matching walk-only package.'
            Remove-Item -LiteralPath $Target -Recurse
        }
    }
    $RejectedNodes = Join-Path $Temp 'unreachable-nodes.txt'
    $Generated = & $NavigationPacker --generate-walk-grid $Source $Materials $RejectedNodes @GenerationOptions --require 2 4 0 2>&1
    Assert-Result ($LASTEXITCODE -eq 1 -and ($Generated -join " ") -cmatch 'required point 0' -and
        !(Test-Path -LiteralPath $RejectedNodes)) 'An unreachable required layer emits a diagnostic and no recipe.'

    $StockMap = Join-Path $Editor 'gamedata/levels/mp_atp'
    $StockTarget = Join-Path $Game 'gamedata/levels/mp_atp'
    $null = New-Item -ItemType Directory -Path $StockMap
    Set-RespawnPoints 0 2 2
    foreach ($Name in 'level', 'level.geom', 'level.cform', 'level.game') {
        Copy-Item -LiteralPath (Join-Path $Source $Name) -Destination $StockMap
    }
    $StockLtx = Join-Path $StockMap 'level.ltx'
    [IO.File]::WriteAllText($StockLtx, "[level_info]`nname = atp`n")
    $StockInputs = @{ CookedRoot = $Editor; GameDataRoot = $Game; NavigationPacker = $NavigationPacker; StockBotMap = $true }
    $BeforeStock = @(Get-ChildItem -LiteralPath $StockMap | Sort-Object Name | Get-FileHash).Hash -join ','
    try { $StockReportPath = & $Prepare @StockInputs }
    catch { Assert-Result $false "A stock map could not be prepared with one command: $($_.Exception.Message)" }
    if (Test-Path -LiteralPath $StockTarget) {
        $Report = Get-Content -Raw -LiteralPath $StockReportPath | ConvertFrom-Json
        $Package = Get-Content -Raw -LiteralPath (Join-Path $StockTarget 'level.navlinks')
        $StockGrid = Join-Path $StockTarget 'level.ai'
        $Hash = (Get-FileHash -LiteralPath $StockGrid).Hash.ToLowerInvariant()
        Assert-Result ($Report.map -ceq 'mp_atp' -and $Report.deathmatchSpawnCount -eq 2 -and
            $Package.Contains("level.spawn -`n") -and $Package.Contains("level.ai $Hash`n")) 'Stock prep bakes and binds a fresh grid without an SDK grid or authored stalker.'
        $Audit = & $NavigationPacker --check-walk-grid $StockGrid 0.65 --seed 0 0 0 --require 2 0 0 2>&1
        Assert-Result ($LASTEXITCODE -eq 0) "The staged native grid connects the stock player starts: $($Audit -join ', ')"
        $StagedLtx = Get-Content -Raw -LiteralPath (Join-Path $StockTarget 'level.ltx')
        Assert-Result ($StagedLtx -match '(?m)^\[map_usage\]\s*$' -and $StagedLtx -match '(?m)^ver=1\.0\s*$' -and
            $StagedLtx -match '(?m)^deathmatch\s*$') 'The loose prepared map is discoverable in the Deathmatch menu.'
        $Replaced = $false
        try { $null = & $Prepare @StockInputs; $Replaced = $true } catch {}
        Assert-Result (!$Replaced -and (Get-FileHash -LiteralPath $StockGrid).Hash.ToLowerInvariant() -ceq $Hash) 'Stock prep refuses to replace an installed map.'
        Remove-Item -LiteralPath $StockTarget -Recurse
    }
    $AfterStock = @(Get-ChildItem -LiteralPath $StockMap | Sort-Object Name | Get-FileHash).Hash -join ','
    Assert-Result ($BeforeStock -ceq $AfterStock) 'Stock preparation leaves all original files intact.'
    $StockSpawn = Join-Path $StockMap 'level.spawn'
    Copy-Item -LiteralPath $CookedSpawn -Destination $StockSpawn
    $ExistingUsage = "[map_usage]`r`nver = 1.0`r`nteamdeathmatch`r`n[weather]`r`nclear = on`r`n"
    [IO.File]::WriteAllText($StockLtx, $ExistingUsage, [Text.UTF8Encoding]::new($true))
    try { $null = & $Prepare @StockInputs }
    catch { Assert-Result $false "A stock map with native spawn data failed to prepare: $($_.Exception.Message)" }
    if (Test-Path -LiteralPath $StockTarget) {
        $StockHash = (Get-FileHash -LiteralPath $StockSpawn).Hash.ToLowerInvariant()
        $Package = Get-Content -Raw -LiteralPath (Join-Path $StockTarget 'level.navlinks')
        Assert-Result ($Package.Contains("level.spawn $StockHash`n") -and
            (Get-FileHash -LiteralPath (Join-Path $StockTarget 'level.spawn')).Hash.ToLowerInvariant() -ceq $StockHash) 'Stock prep preserves and binds optional native map entities.'
        $StagedLtxPath = Join-Path $StockTarget 'level.ltx'
        $LtxBytes = [IO.File]::ReadAllBytes($StagedLtxPath)
        $StagedLtx = [IO.File]::ReadAllText($StagedLtxPath)
        Assert-Result (($LtxBytes[0..2] -join ',') -ceq '239,187,191' -and
            [regex]::Matches($StagedLtx, '(?m)^\[map_usage\]').Count -eq 1 -and $StagedLtx.Contains('teamdeathmatch') -and
            $StagedLtx.Contains('clear = on') -and $StagedLtx -match '(?m)^deathmatch\s*$') 'The staged map merges Deathmatch metadata into the existing section and preserves other modes and the encoding.'
        Remove-Item -LiteralPath $StockTarget -Recurse
    }
    [IO.File]::WriteAllText($StockLtx, ($ExistingUsage -replace '1\.0','2.0'))
    $WrongVersion = ''
    try { $null = & $Prepare @StockInputs } catch { $WrongVersion = $_.Exception.Message }
    Assert-Result ($WrongVersion -like '*differs from preset version*' -and !(Test-Path -LiteralPath $StockTarget)) 'A differently versioned stock map is not staged under a misleading identity.'
    [IO.File]::WriteAllText($StockLtx, $ExistingUsage)
    Set-RespawnPoints 0 2 9
    Copy-Item -LiteralPath (Join-Path $Source 'level.game') -Destination $StockMap -Force
    $StockFailure = ''
    try { $null = & $Prepare @StockInputs } catch { $StockFailure = $_.Exception.Message }
    Assert-Result ($StockFailure -like '*required point*' -and !(Test-Path -LiteralPath $StockTarget) -and
        @(Get-ChildItem -LiteralPath (Split-Path -Parent $StockTarget) -Filter '.w1-*' -Force).Count -eq 0) 'An unreachable stock player start leaves no staged or partial map.'
    $NoPreset = ''
    try { $null = & $Prepare @StockInputs -Map w1_arena } catch { $NoPreset = $_.Exception.Message }
    Assert-Result ($NoPreset -like '*preset*') 'Stock preparation requires a checked-in preset for the selected map.'
    $Overrides = ''
    try { $null = & $Prepare @StockInputs -BakeCellSize 1 } catch { $Overrides = $_.Exception.Message }
    Assert-Result ($Overrides -like '*preset without manual*') 'The stock preset cannot silently be overridden by manual staging options.'
    Set-RespawnPoints 0 2 12

    # Substitute a ZIP-backed extractor for the Windows xrCompress process. The real packer
    # consumes its output, including the material bytes and all archive-stage validation.
    $ArchiveTool = Join-Path $Temp 'archive extractor.ps1'
    @'
$ErrorActionPreference = 'Stop'
Add-Content -LiteralPath (Join-Path $PSScriptRoot 'archive-extractor-trace.txt') -Value (Get-Location).Path
if ($args[0] -cne '-unpack-selected' -or !(Test-Path -LiteralPath $args[1])) { exit 3 }
$Delimiter = [array]::IndexOf($args, '--')
if ($Delimiter -lt 4 -or $Delimiter -eq $args.Count - 1) { exit 4 }
$Selectors = $args[3..($Delimiter - 1)]
if (($Selectors -join ',') -cne 'levels/mp_atp/,gamemtl.xr' -and ($Selectors -join ',') -cne 'gamemtl.xr') { exit 5 }
$ArchivePaths = $args[($Delimiter + 1)..($args.Count - 1)]
if ($Selectors[0] -eq 'levels/mp_atp/') {
    Add-Content -LiteralPath (Join-Path $PSScriptRoot 'archive-selection-trace.txt') -Value (($ArchivePaths | ForEach-Object { Split-Path -Leaf $_ }) -join ',')
}
$Found = $false
foreach ($Archive in $ArchivePaths) {
    $Zip = [IO.Compression.ZipFile]::OpenRead($Archive)
    try {
        foreach ($Entry in $Zip.Entries) {
            $Selected = $false
            foreach ($Selector in $Selectors) {
                if ($Entry.FullName -ceq $Selector -or ($Selector.EndsWith('/') -and $Entry.FullName.StartsWith($Selector))) {
                    $Selected = $true
                }
            }
            if ($Selected) {
                $Output = Join-Path $args[2] $Entry.FullName
                $null = [IO.Directory]::CreateDirectory((Split-Path -Parent $Output))
                [IO.Compression.ZipFileExtensions]::ExtractToFile($Entry, $Output, $true)
                $Found = $true
            }
        }
    }
    finally { $Zip.Dispose() }
}
if (!$Found) { exit 6 }
exit 0
'@ | Set-Content -LiteralPath $ArchiveTool -Encoding utf8NoBOM

    function New-MockArchive([string] $Path, [hashtable] $Entries) {
        $Zip = [IO.Compression.ZipFile]::Open($Path, [IO.Compression.ZipArchiveMode]::Create)
        try {
            foreach ($Entry in $Entries.GetEnumerator()) {
                $Content = $Zip.CreateEntry($Entry.Key).Open()
                try { $Content.Write($Entry.Value, 0, $Entry.Value.Length) }
                finally { $Content.Dispose() }
            }
        }
        finally { $Zip.Dispose() }
    }

    $Original = Join-Path $Temp 'original game'
    $ArchiveGame = Join-Path $Temp 'archive runtime'
    $ArchiveTarget = Join-Path $ArchiveGame 'gamedata/levels/mp_atp'
    $ArchiveMaterials = Join-Path $ArchiveGame 'gamedata/gamemtl.xr'
    $MapArchive = Join-Path $Original 'mp/mp_atp.xdb0'
    $SecondArchive = Join-Path $Original 'mp/mp_atp.xdb1'
    $MapWithMaterial = Join-Path $Temp 'map with materials.xdb'
    foreach ($Dir in 'mp', 'resources', 'patches', 'gamedata') {
        $null = New-Item -ItemType Directory -Path (Join-Path $Original $Dir) -Force
    }
    $null = New-Item -ItemType Directory -Path $ArchiveGame
    Set-RespawnPoints 0 2 2
    Copy-Item -LiteralPath (Join-Path $Source 'level.game') -Destination $StockMap -Force
    $MapEntries = @{ 'textures/unrelated.dds' = [byte[]](9) }
    foreach ($Name in 'level', 'level.ltx', 'level.geom', 'level.cform', 'level.game') {
        $MapEntries["levels/mp_atp/$Name"] = [IO.File]::ReadAllBytes((Join-Path $StockMap $Name))
    }
    New-MockArchive $MapArchive $MapEntries
    New-MockArchive $SecondArchive @{ 'levels/mp_atp/level.spawn' = [IO.File]::ReadAllBytes($StockSpawn) }
    New-MockArchive (Join-Path $Original 'resources/gamedata.db0') @{ 'gamemtl.xr' = [byte[]](5,6,7) }
    New-MockArchive (Join-Path $Original 'patches/patch.xdb0') @{ 'gamemtl.xr' = $BakeMaterials }
    [IO.File]::WriteAllBytes((Join-Path $Original 'gamedata/gamemtl.xr'), [byte[]](99))
    $MapEntries['gamemtl.xr'] = $BakeMaterials
    New-MockArchive $MapWithMaterial $MapEntries
    $OriginalHash = (Get-FileHash -LiteralPath $MapArchive).Hash
    $ArchiveInputs = @{ MapArchive = @($MapArchive, $SecondArchive); ArchiveTool = $ArchiveTool; GameDataRoot = $ArchiveGame; NavigationPacker = $NavigationPacker }
    $BeforeDirectory = (Get-Location).Path
    try { $ManifestPath = & $Prepare @ArchiveInputs }
    catch { Assert-Result $false "Direct stock archive preparation failed: $($_.Exception.Message)" }
    Assert-Result ((Get-Location).Path -ceq $BeforeDirectory -and (Get-FileHash -LiteralPath $MapArchive).Hash -ceq $OriginalHash) 'Archive preparation preserves the source archives and restores the working directory.'
    if (Test-Path -LiteralPath $ArchiveTarget) {
        $Manifest = Get-Content -Raw -LiteralPath $ManifestPath | ConvertFrom-Json
        $FileHash = (Get-FileHash -LiteralPath $ArchiveMaterials).Hash
        Assert-Result ($Manifest.map -ceq 'mp_atp' -and $Manifest.materials.sha256 -ceq $FileHash -and
            [Convert]::ToHexString([IO.File]::ReadAllBytes($ArchiveMaterials)) -ceq [Convert]::ToHexString($BakeMaterials) -and
            (Test-Path -LiteralPath (Join-Path $ArchiveTarget 'level.spawn')) -and
            !(Test-Path -LiteralPath (Join-Path $ArchiveGame 'gamedata/textures'))) 'The patch material library is bound and installed with the map, including the explicitly supplied second archive part.'
        Remove-Item -LiteralPath $ArchiveTarget -Recurse
        $ArchiveInputs.MapArchive = $MapWithMaterial
        try { $null = & $Prepare @ArchiveInputs }
        catch { Assert-Result $false "An archive with its own materials did not prepare: $($_.Exception.Message)" }
        Assert-Result ((Test-Path -LiteralPath $ArchiveTarget) -and (Get-FileHash -LiteralPath $ArchiveMaterials).Hash -ceq $FileHash) 'An embedded library needs no original installation and reuses an identical runtime library.'
        if (Test-Path -LiteralPath $ArchiveTarget) { Remove-Item -LiteralPath $ArchiveTarget -Recurse }
        $RelocatedArchive = Join-Path $Temp 'relocated archive.xdb'
        Copy-Item -LiteralPath $MapArchive -Destination $RelocatedArchive
        $RelocatedInputs = $ArchiveInputs.Clone()
        $RelocatedInputs.MapArchive = $RelocatedArchive
        $RelocatedInputs.OriginalGameRoot = $Original
        try { $null = & $Prepare @RelocatedInputs }
        catch { Assert-Result $false "A relocated archive did not resolve its original resource directory: $($_.Exception.Message)" }
        Assert-Result (Test-Path -LiteralPath $ArchiveTarget) 'Explicit original installation resolution works for a relocated map archive.'
        if (Test-Path -LiteralPath $ArchiveTarget) { Remove-Item -LiteralPath $ArchiveTarget -Recurse }
        [IO.File]::WriteAllBytes($ArchiveMaterials, [byte[]](99))
        $Conflict = ''
        try { $null = & $Prepare @ArchiveInputs } catch { $Conflict = $_.Exception.Message }
        Assert-Result ($Conflict -like '*gamemtl.xr*differs*' -and !(Test-Path -LiteralPath $ArchiveTarget) -and
            [IO.File]::ReadAllBytes($ArchiveMaterials)[0] -eq 99) 'An existing different runtime library is preserved and prevents publishing a stale map.'
        Remove-Item -LiteralPath $ArchiveMaterials
    }
    $WrongMapArchive = Join-Path $Temp 'another map.xdb'
    New-MockArchive $WrongMapArchive @{ 'levels/mp_atp2/level' = [byte[]](9); 'gamemtl.xr' = $BakeMaterials }
    $ArchiveInputs.MapArchive = $WrongMapArchive
    $WrongMap = ''
    try { $null = & $Prepare @ArchiveInputs } catch { $WrongMap = $_.Exception.Message }
    Assert-Result ($WrongMap -like '*do not contain a cooked mp_atp*' -and !(Test-Path -LiteralPath $ArchiveTarget) -and
        !(Test-Path -LiteralPath $ArchiveMaterials)) 'Archive preparation requires the exact selected map and does not publish materials by themselves.'
    $ArchiveInputs.MapArchive = $MapArchive
    $ArchiveInputs.OriginalGameRoot = Join-Path $Temp 'material archives missing'
    $null = New-Item -ItemType Directory -Path $ArchiveInputs.OriginalGameRoot
    $MissingArchiveMaterials = ''
    try { $null = & $Prepare @ArchiveInputs } catch { $MissingArchiveMaterials = $_.Exception.Message }
    Assert-Result ($MissingArchiveMaterials -like '*gamemtl.xr*' -and !(Test-Path -LiteralPath $ArchiveTarget) -and
        !(Test-Path -LiteralPath $ArchiveMaterials)) 'Missing archived materials leave no staged map or material file.'
    $DiscoveryGame = Join-Path $Temp 'discovery runtime'
    $null = New-Item -ItemType Directory -Path $DiscoveryGame
    $DiscoveryTarget = Join-Path $DiscoveryGame 'gamedata/levels/mp_atp'
    $DiscoveryInputs = @{ OriginalGameRoot = $Original; ArchiveTool = $ArchiveTool; GameDataRoot = $DiscoveryGame; NavigationPacker = $NavigationPacker }
    $SelectionTrace = Join-Path $Temp 'archive-selection-trace.txt'
    $ExpectedParts = @(0..10 | ForEach-Object { "mp_atp.xdb$_" })
    $ExpectedParts[10] = 'MP_ATP.XDB10'
    foreach ($Part in 2..10) {
        New-MockArchive (Join-Path $Original "mp/$($ExpectedParts[$Part])") @{ 'textures/unrelated.dds' = [byte[]]($Part) }
    }
    foreach ($Other in 'mp_atp2.xdb0', 'mp_atp.xdb0.bak', 'mp_atp_custom.xdb') {
        [IO.File]::WriteAllText((Join-Path $Original "mp/$Other"), 'Not a valid archive')
    }
    $null = New-Item -ItemType Directory -Path (Join-Path $Original 'mp/backup')
    Copy-Item -LiteralPath $MapWithMaterial -Destination (Join-Path $Original 'mp/backup/mp_atp.db')

    try { $DiscoveredReport = & $Prepare @DiscoveryInputs }
    catch { Assert-Result $false "Folder-based archive preparation failed: $($_.Exception.Message)" }
    if (Test-Path -LiteralPath $DiscoveryTarget) {
        $Report = Get-Content -Raw -LiteralPath $DiscoveredReport | ConvertFrom-Json
        $ExtractedMaterialsHash = (Get-FileHash -LiteralPath (Join-Path $DiscoveryGame 'gamedata/gamemtl.xr')).Hash
        Assert-Result ($Report.map -ceq 'mp_atp' -and $Report.materials.sha256 -ceq $ExtractedMaterialsHash -and
            (Test-Path -LiteralPath (Join-Path $DiscoveryTarget 'level.spawn'))) 'The original folder supplies both the multipart map and the matching resource library.'
        Assert-Result ((Get-Content -LiteralPath $SelectionTrace -Tail 1) -ceq ($ExpectedParts -join ',')) 'Exact stock archive parts mount in numeric order and nearby names or nested backups are ignored.'
        Remove-Item -LiteralPath $DiscoveryTarget -Recurse
    }

    $FlatOriginal = Join-Path $Temp 'flat game install'
    $null = New-Item -ItemType Directory -Path $FlatOriginal
    Copy-Item -LiteralPath $MapWithMaterial -Destination (Join-Path $FlatOriginal 'mp_atp.db')
    $FlatInputs = $DiscoveryInputs.Clone()
    $FlatInputs.OriginalGameRoot = $FlatOriginal
    try { $null = & $Prepare @FlatInputs }
    catch { Assert-Result $false "A flat installation with a single unnumbered archive failed: $($_.Exception.Message)" }
    Assert-Result (Test-Path -LiteralPath $DiscoveryTarget) 'An exact unnumbered .db archive in the installation root is supported.'
    if (Test-Path -LiteralPath $DiscoveryTarget) { Remove-Item -LiteralPath $DiscoveryTarget -Recurse }

    $Attempts = @(Get-Content -LiteralPath $SelectionTrace).Count
    $DiscoveryFailure = ''
    $MissingInputs = $DiscoveryInputs.Clone()
    $MissingInputs.OriginalGameRoot = $ArchiveInputs.OriginalGameRoot
    try { $null = & $Prepare @MissingInputs }
    catch { $DiscoveryFailure = $_.Exception.Message }
    Assert-Result ($DiscoveryFailure -like '*No archive*mp_atp*') 'An original folder without the selected map reports what was missing.'

    $DuplicateFamily = Join-Path $Original 'mp_atp.db'
    Copy-Item -LiteralPath $MapWithMaterial -Destination $DuplicateFamily
    $DiscoveryFailure = ''
    try { $null = & $Prepare @DiscoveryInputs } catch { $DiscoveryFailure = $_.Exception.Message }
    Assert-Result ($DiscoveryFailure -like '*Multiple archive sets*mp_atp*-MapArchive*') 'Competing archive sets require the existing explicit archive input.'
    Remove-Item -LiteralPath $DuplicateFamily

    $DuplicatePart = Join-Path $Original 'mp/mp_atp.xdb02'
    Copy-Item -LiteralPath $MapWithMaterial -Destination $DuplicatePart
    $DiscoveryFailure = ''
    try { $null = & $Prepare @DiscoveryInputs } catch { $DiscoveryFailure = $_.Exception.Message }
    Assert-Result ($DiscoveryFailure -like '*Duplicate archive part 2*') 'Alternate spellings of the same volume fail before extraction.'
    Remove-Item -LiteralPath $DuplicatePart

    Remove-Item -LiteralPath (Join-Path $Original 'mp/mp_atp.xdb2')
    $DiscoveryFailure = ''
    try { $null = & $Prepare @DiscoveryInputs } catch { $DiscoveryFailure = $_.Exception.Message }
    Assert-Result ($DiscoveryFailure -like '*missing part 2*' -and @(Get-Content -LiteralPath $SelectionTrace).Count -eq $Attempts -and
        !(Test-Path -LiteralPath $DiscoveryTarget)) 'Missing parts and ambiguous installations are rejected before invoking the extractor or staging anything.'

    $ExtractionRoots = @(Get-Content -LiteralPath (Join-Path $Temp 'archive-extractor-trace.txt'))
    Assert-Result ($ExtractionRoots.Count -ge 5 -and @($ExtractionRoots | Where-Object { Test-Path -LiteralPath $_ }).Count -eq 0) 'Each archive attempt cleans its scratch directory.'
    Set-RespawnPoints 0 2 12

    $StepDirectory = Join-Path $Temp 'steps'
    $null = New-Item -ItemType Directory -Path $StepDirectory
    $StepCform = Join-Path $StepDirectory 'level.cform'
    $Stream = [IO.MemoryStream]::new()
    $Writer = [IO.BinaryWriter]::new($Stream)
    try {
        $Writer.Write([uint32] 4)
        $Writer.Write([uint32] 8)
        $Writer.Write([uint32] 6)
        $Writer.Write([byte[]]::new(24))
        foreach ($Coordinate in -1,0,-1, -1,0,1, 1.5,0,1, 1.5,0,-1, 1.5,0.25,-1, 1.5,0.25,1, 3,0.25,1, 3,0.25,-1) {
            $Writer.Write([single] $Coordinate)
        }
        foreach ($Field in 0,1,2,0, 0,2,3,0, 4,5,6,0, 4,6,7,0, 3,4,5,0, 3,5,2,0) { $Writer.Write([uint32] $Field) }
        [IO.File]::WriteAllBytes($StepCform, $Stream.ToArray())
    }
    finally { $Writer.Dispose() }
    $StepNodes = Join-Path $Temp 'steps.txt'
    $StepGrid = Join-Path $Temp 'step-level.ai'
    $StepOptions = @(1, 0.125, '--bounds', -1,-1,-1, 3,3,1, '--standing', 0.2,1.8,30, '--steps', 0,0.25)
    $Generated = & $NavigationPacker --generate-walk-grid $StepDirectory $Materials $StepNodes @StepOptions --seed 2 0.25 0 --require 0 0 0 2>&1
    $StepReady = $LASTEXITCODE -eq 0 -and (Test-Path -LiteralPath $StepNodes)
    Assert-Result $StepReady "The real packer accepts a step-down-only profile. Output: $($Generated -join ', ')"
    if ($StepReady) {
        $null = & $NavigationPacker --write-walk-grid $StepNodes $StepGrid 11 1 43 ab
        Assert-Result ($LASTEXITCODE -eq 0) 'The step recipe writes as native level.ai.'
        $Walk = & $NavigationPacker --check-walk-grid $StepGrid 0.125 --seed 2 0.25 0 --require 0 0 0 2>&1
        Assert-Result ($LASTEXITCODE -eq 0 -and $Walk -ccontains 'required[0] node=0 reachable') 'The step-down link reaches the low tread in the native graph.'
        $Walk = & $NavigationPacker --check-walk-grid $StepGrid 0.125 --seed 0 0 0 --require 2 0.25 0 2>&1
        Assert-Result ($LASTEXITCODE -eq 1 -and $Walk -ccontains 'required[0] node=2 unreachable') 'Native export keeps the reverse step-up link disabled.'
    }

    $RampDirectory = Join-Path $Temp 'ramps'
    $null = New-Item -ItemType Directory -Path $RampDirectory
    $RampCform = Join-Path $RampDirectory 'level.cform'
    $Stream = [IO.MemoryStream]::new()
    $Writer = [IO.BinaryWriter]::new($Stream)
    try {
        $Writer.Write([uint32] 4)
        $Writer.Write([uint32] 8)
        $Writer.Write([uint32] 6)
        $Writer.Write([byte[]]::new(24))
        foreach ($Coordinate in -1,0,-1, -1,0,1, 1.5,0,1, 1.5,0,-1, 3.5,1,1, 3.5,1,-1, 5,1,1, 5,1,-1) {
            $Writer.Write([single] $Coordinate)
        }
        foreach ($Field in 0,1,2,0, 0,2,3,0, 3,2,4,0, 3,4,5,0, 5,4,6,0, 5,6,7,0) { $Writer.Write([uint32] $Field) }
        [IO.File]::WriteAllBytes($RampCform, $Stream.ToArray())
    }
    finally { $Writer.Dispose() }
    $RampNodes = Join-Path $Temp 'ramps.txt'
    $RampGrid = Join-Path $Temp 'ramp-level.ai'
    $RampOptions = @(1, 0.125, '--bounds', -1,-1,-1, 5,4,1, '--standing', 0.2,1.8,30)
    $Generated = & $NavigationPacker --generate-walk-grid $RampDirectory $Materials $RampNodes @RampOptions --seed 0 0 0 --require 4 1 0 2>&1
    $RampReady = $LASTEXITCODE -eq 0 -and (Test-Path -LiteralPath $RampNodes)
    Assert-Result $RampReady "The real packer finds a route through both continuous ramp seams. Output: $($Generated -join ', ')"
    if ($RampReady) {
        $null = & $NavigationPacker --write-walk-grid $RampNodes $RampGrid 11 1 44 ab --bake-cover $RampDirectory $Materials
        Assert-Result ($LASTEXITCODE -eq 0) 'The ramp recipe writes and bakes cover as native level.ai.'
        $Walk = & $NavigationPacker --check-walk-grid $RampGrid 0.125 --seed 0 0 0 --require 4 1 0 2>&1
        Assert-Result ($LASTEXITCODE -eq 0 -and $Walk -ccontains 'required[0] node=4 reachable') 'The native grid retains the uphill route through both seams.'
        $Walk = & $NavigationPacker --check-walk-grid $RampGrid 0.125 --seed 4 1 0 --require 0 0 0 2>&1
        Assert-Result ($LASTEXITCODE -eq 0 -and $Walk -ccontains 'required[0] node=0 reachable') 'The reverse route connects both ramp seams after native export.'
    }

    $BendDirectory = Join-Path $Temp 'ramp-bend'
    $null = New-Item -ItemType Directory -Path $BendDirectory
    $BendCform = Join-Path $BendDirectory 'level.cform'
    $Stream = [IO.MemoryStream]::new()
    $Writer = [IO.BinaryWriter]::new($Stream)
    try {
        $Writer.Write([uint32] 4)
        $Writer.Write([uint32] 6)
        $Writer.Write([uint32] 4)
        $Writer.Write([byte[]]::new(24))
        foreach ($Coordinate in -1,-0.625,-1, -1,-0.625,1, 1.5,0,1, 1.5,0,-1, 5,1.75,1, 5,1.75,-1) {
            $Writer.Write([single] $Coordinate)
        }
        foreach ($Field in 0,1,2,0, 0,2,3,0, 3,2,4,0, 3,4,5,0) { $Writer.Write([uint32] $Field) }
        [IO.File]::WriteAllBytes($BendCform, $Stream.ToArray())
    }
    finally { $Writer.Dispose() }
    $BendNodes = Join-Path $Temp 'ramp-bend.txt'
    $BendGrid = Join-Path $Temp 'ramp-bend-level.ai'
    $BendOptions = @(1, 0.125, '--bounds', -1,-2,-1, 5,4,1, '--standing', 0.2,1.8,30)
    $Generated = & $NavigationPacker --generate-walk-grid $BendDirectory $Materials $BendNodes @BendOptions --seed 0 -0.375 0 --require 4 1.25 0 2>&1
    $BendReady = $LASTEXITCODE -eq 0 -and (Test-Path -LiteralPath $BendNodes)
    Assert-Result $BendReady "The real packer finds a route through a continuous change of ramp slope. Output: $($Generated -join ', ')"
    if ($BendReady) {
        $null = & $NavigationPacker --write-walk-grid $BendNodes $BendGrid 11 1 45 ab --bake-cover $BendDirectory $Materials
        Assert-Result ($LASTEXITCODE -eq 0) 'The ramp-bend recipe writes and bakes cover as native level.ai.'
        $Walk = & $NavigationPacker --check-walk-grid $BendGrid 0.125 --seed 0 -0.375 0 --require 4 1.25 0 2>&1
        Assert-Result ($LASTEXITCODE -eq 0 -and $Walk -ccontains 'required[0] node=4 reachable') 'The native grid retains the uphill route through the slope change.'
        $Walk = & $NavigationPacker --check-walk-grid $BendGrid 0.125 --seed 4 1.25 0 --require 0 -0.375 0 2>&1
        Assert-Result ($LASTEXITCODE -eq 0 -and $Walk -ccontains 'required[0] node=0 reachable') 'The downhill ramp-to-ramp route survives native export.'
    }

    $CrouchDirectory = Join-Path $Temp 'crouch-corridor'
    $null = New-Item -ItemType Directory -Path $CrouchDirectory
    $CrouchCform = Join-Path $CrouchDirectory 'level.cform'
    $Stream = [IO.MemoryStream]::new()
    $Writer = [IO.BinaryWriter]::new($Stream)
    try {
        $Writer.Write([uint32] 4)
        $Writer.Write([uint32] 8)
        $Writer.Write([uint32] 4)
        $Writer.Write([byte[]]::new(24))
        foreach ($Coordinate in -1,0,-1, -1,0,1, 5,0,1, 5,0,-1, 0.6,1.3,-1, 0.6,1.3,1, 2.4,1.3,1, 2.4,1.3,-1) {
            $Writer.Write([single] $Coordinate)
        }
        foreach ($Field in 0,1,2,0, 0,2,3,0, 4,5,6,0, 4,6,7,0) { $Writer.Write([uint32] $Field) }
        [IO.File]::WriteAllBytes($CrouchCform, $Stream.ToArray())
    }
    finally { $Writer.Dispose() }
    $CrouchNodes = Join-Path $Temp 'crouch-nodes.txt'
    $CrouchGrid = Join-Path $CrouchDirectory 'level.ai'
    $CrouchOptions = @(1, 0.125, '--bounds', -1,-1,-1, 5,4,1, '--standing', 0.25,1.75,30)
    $Generated = & $NavigationPacker --generate-walk-grid $CrouchDirectory $Materials $CrouchNodes @CrouchOptions --seed 4 0 0 --require 0 0 0 2>&1
    Assert-Result ($LASTEXITCODE -eq 1 -and !(Test-Path -LiteralPath $CrouchNodes)) 'The low corridor is unreachable in standing-only generation.'
    $Generated = & $NavigationPacker --generate-walk-grid $CrouchDirectory $Materials $CrouchNodes @CrouchOptions --crouch 0.125 1.125 --seed 4 0 0 --require 0 0 0 2>&1
    $CrouchReady = $LASTEXITCODE -eq 0 -and (Test-Path -LiteralPath $CrouchNodes)
    Assert-Result $CrouchReady "The real packer finds the opted-in crouch route. Output: $($Generated -join ', ')"
    if ($CrouchReady) {
        $Recipe = Get-Content -Raw -LiteralPath $CrouchNodes
        $ProfileHeader = 'arena_baked_nodes 3 0 0 - profile 0.25 1.75 0.125 1.125'
        Assert-Result ($Recipe.StartsWith("$ProfileHeader`n") -and $Recipe.Contains("1 0 0 126 0 0 - - - - crouching 4 - 2 -`n")) 'The portable recipe records crouch links without a standing route.'
        $Rejected = & $NavigationPacker --write-walk-grid $CrouchNodes $CrouchGrid 11 1 46 ab 2>&1
        Assert-Result ($LASTEXITCODE -eq 1 -and ($Rejected -join ' ') -cmatch 'native level[.]ai.*crouch stance' -and
            !(Test-Path -LiteralPath $CrouchGrid)) 'Native writing refuses stance recipes without creating level.ai.'
        $StanceName = 'level.navstance'
        $StancePath = Join-Path $CrouchDirectory $StanceName
        $CrouchPackage = Join-Path $CrouchDirectory 'level.navlinks'
        Copy-Item -LiteralPath (Join-Path $Source 'level.game') -Destination $CrouchDirectory
        $InvalidNodes = Join-Path $Temp 'invalid-crouch.txt'
        $InvalidRecipes = @(
            @{ Recipe = $Recipe.Replace('crouching 4 - 2 -', 'crouching 4 - 5 -'); Diagnostic = 'invalid crouch link' }
            @{ Recipe = $Recipe.Replace('crouching 4 - 2 -', 'crouching 4 - 3 -'); Diagnostic = 'invalid crouch link' }
            @{ Recipe = $Recipe.Replace('crouching 4 - 2 -', 'standing 4 - 2 -'); Diagnostic = 'invalid baked node' }
            @{ Recipe = $Recipe.Replace('crouching 4 - 2 -', 'crouching 4 - 2'); Diagnostic = 'invalid baked node' }
            @{ Recipe = $Recipe.Replace('crouching 4 - 2 -', 'crouching 4 - 2 - extra'); Diagnostic = 'invalid baked node' }
            @{ Recipe = $Recipe.Replace('2 0 0 126 0 0 - - - - crouching', '2 0 0 126 0 0 - - 1 - crouching'); Diagnostic = 'standing link.*crouch-only' }
            @{ Recipe = $Recipe.Replace('3 0 0 126 0 0 - - 0 - both', '3 0 0 126 0 0 2 - 0 - both'); Diagnostic = 'standing link.*crouch-only' }
        )
        if ($Recipe.StartsWith("$ProfileHeader`n")) {
            foreach ($Profile in 'profile 0.25 1.75 0.26 1.125', 'profile NaN 1.75 0.125 1.125', 'profile 0.25 1.75 0.125') {
                $InvalidRecipes += @{ Recipe = $Recipe.Replace($ProfileHeader, "arena_baked_nodes 3 0 0 - $Profile"); Diagnostic = 'invalid baked stance profile' }
            }
        }
        foreach ($InvalidRecipe in $InvalidRecipes) {
            Assert-Result ($InvalidRecipe.Recipe -cne $Recipe) 'The invalid-recipe mutation must change the source.'
            [IO.File]::WriteAllText($InvalidNodes, $InvalidRecipe.Recipe)
            $Rejected = & $NavigationPacker --bake-package $CrouchDirectory $Materials w1_arena 1.0 $InvalidNodes 11 1 47 ab 2>&1
            Assert-Result ($LASTEXITCODE -eq 1 -and ($Rejected -join ' ') -cmatch $InvalidRecipe.Diagnostic -and
                @(Test-Path -LiteralPath $CrouchGrid, $StancePath, $CrouchPackage | Where-Object { $_ }).Count -eq 0) "Malformed recipe should report $($InvalidRecipe.Diagnostic) and leave no outputs. Received: $($Rejected -join ' ')."
        }
        [IO.File]::WriteAllText($StancePath, 'existing stance')
        $Rejected = & $NavigationPacker --bake-package $CrouchDirectory $Materials w1_arena 1.0 $CrouchNodes 11 1 47 ab 2>&1
        Assert-Result ($LASTEXITCODE -eq 1 -and ($Rejected -join ' ') -cmatch 'already exists.*level.navstance' -and
            [IO.File]::ReadAllText($StancePath) -ceq 'existing stance' -and !(Test-Path -LiteralPath $CrouchGrid)) 'An existing stance file blocks publication.'
        Remove-Item -LiteralPath $StancePath

        $Packed = & $NavigationPacker --bake-package $CrouchDirectory $Materials w1_arena 1.0 $CrouchNodes 11 1 47 ab 2>&1
        $PackReady = $LASTEXITCODE -eq 0 -and @($CrouchGrid, $StancePath, $CrouchPackage | Where-Object { Test-Path -LiteralPath $_ }).Count -eq 3
        Assert-Result $PackReady "The packer publishes native standing links and the stance companion together. Output: $($Packed -join ', ')"
        if ($PackReady) {
            $Native = [IO.File]::ReadAllBytes($CrouchGrid)
            $Stance = [IO.File]::ReadAllBytes($StancePath)
            $Package = Get-Content -Raw -LiteralPath $CrouchPackage
            $GridHash = (Get-FileHash -LiteralPath $CrouchGrid).Hash.ToLowerInvariant()
            $StanceHash = (Get-FileHash -LiteralPath $StancePath).Hash.ToLowerInvariant()
            Assert-Result ($Package.StartsWith("arena_navlinks 3`n") -and $Package.Contains("level.ai $GridHash`n") -and
                $Package.Contains("level.navstance $StanceHash`n")) 'The manifest binds the exact native grid and stance bytes.'
            $HasStanceRows = $Stance.Length -eq 129 -and [Text.Encoding]::ASCII.GetString($Stance, 0, 4) -ceq 'ANST' -and
                [BitConverter]::ToUInt32($Stance, 4) -eq 2 -and [BitConverter]::ToUInt32($Stance, 24) -eq 5
            Assert-Result ($HasStanceRows -and [BitConverter]::ToUInt64($Stance, 8) -eq [BitConverter]::ToUInt64($Native, 40) -and
                [BitConverter]::ToUInt64($Stance, 16) -eq [BitConverter]::ToUInt64($Native, 48)) 'The companion names the generated native grid.'
            if ($HasStanceRows) {
                Assert-Result ([BitConverter]::ToSingle($Stance, 28) -eq 0.25 -and [BitConverter]::ToSingle($Stance, 32) -eq 1.75 -and
                    [BitConverter]::ToSingle($Stance, 36) -eq 0.125 -and [BitConverter]::ToSingle($Stance, 40) -eq 1.125) 'The companion preserves the original standing and crouch clearance dimensions.'
                for ($Node = 0; $Node -lt 5; $Node++) {
                    $Offset = 44 + 17 * $Node
                    $Left = if ($Node -eq 0) { [uint32]::MaxValue } else { $Node - 1 }
                    $Right = if ($Node -eq 4) { [uint32]::MaxValue } else { $Node + 1 }
                    $Pose = if ($Node -in 1, 2) { 1 } else { 2 }
                    Assert-Result ($Stance[$Offset] -eq $Pose -and [BitConverter]::ToUInt32($Stance, $Offset + 1) -eq $Left -and
                        [BitConverter]::ToUInt32($Stance, $Offset + 9) -eq $Right) "Native node $Node keeps its posture and both remapped crouch destinations."
                }
            }
            $Walk = & $NavigationPacker --check-walk-grid $CrouchGrid 0.125 --seed 4 0 0 --require 3 0 0 --require 0 0 0 2>&1
            Assert-Result ($LASTEXITCODE -eq 1 -and $Walk -ccontains 'required[0] node=3 reachable' -and
                $Walk -ccontains 'required[1] node=0 unreachable') 'Native adjacency retains standing links and cannot cross the crouch-only corridor.'
            Remove-Item -LiteralPath $CrouchPackage
            $Rejected = & $NavigationPacker $CrouchDirectory $Materials w1_arena 1.0 2>&1
            Assert-Result ($LASTEXITCODE -eq 1 -and ($Rejected -join ' ') -cmatch 'level.navstance' -and
                !(Test-Path -LiteralPath $CrouchPackage)) 'Standing-only repackaging cannot orphan a stance file.'
        }

        $CrouchStage = $Inputs.Clone()
        $CrouchStage.Remove('AutoLadders')
        $CrouchStage.BakedNodes = $CrouchNodes
        $CrouchStage.BakeCellSize = 1
        [IO.File]::WriteAllText((Join-Path $Source $StanceName), 'stale editor copy')
        Copy-Item -LiteralPath $CrouchCform -Destination $MainForm -Force
        try { $null = & $Prepare @CrouchStage }
        catch { Assert-Result $false "Crouch routes did not stage through W1: $($_.Exception.Message)" }
        finally {
            Remove-Item -LiteralPath (Join-Path $Source $StanceName)
            [IO.File]::WriteAllBytes($MainForm, $Regular)
        }
        if (Test-Path -LiteralPath $Target) {
            $Report = Get-Content -Raw -LiteralPath (Join-Path $Target 'w1-fixture.json') | ConvertFrom-Json
            $Stamp = @($Report.files | Where-Object name -ceq $StanceName)
            $Published = Join-Path $Target $StanceName
            Assert-Result ($Stamp.Count -eq 1 -and (Test-Path -LiteralPath $Published) -and
                $Stamp[0].sha256 -ceq (Get-FileHash -LiteralPath $Published).Hash -and (Get-Item -LiteralPath $Published).Length -eq 129) 'W1 installs and records the freshly generated companion.'
            Remove-Item -LiteralPath $Target -Recurse
        }
    }

    [IO.File]::WriteAllBytes($Materials, [byte[]] (7, 8, 9))
    $Packet[64] = 1 # This fixture's game type mask now enables single-player only.
    [IO.File]::WriteAllBytes($CookedSpawn, (ConvertTo-Chunk 0 $Packet))
    $null = & $Prepare @Inputs
    $DisabledPackage = Get-Content -Raw -LiteralPath (Join-Path $Target 'level.navlinks')
    Assert-Result ($DisabledPackage -cnotmatch '(?m)^clmbl#0 ' -and
        (Select-String -Quiet -LiteralPath (Join-Path $Target 'w1-ladders.txt') -Pattern 'disabled in deathmatch')) 'A mode-disabled ladder is diagnosed and omitted from the navigation package.'
}
finally {
    if (Test-Path -LiteralPath $Temp) { Remove-Item -LiteralPath $Temp -Force -Recurse }
}
if ($Failures.Count) {
    foreach ($Failure in $Failures) { [Console]::Error.WriteLine($Failure) }
    exit 1
}
Write-Output 'W1 fixture preparation checks passed.'
