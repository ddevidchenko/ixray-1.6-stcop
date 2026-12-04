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
        $Writer.Write([byte[]]::new(23))
    }
    [IO.File]::WriteAllBytes((Join-Path $Directory 'level.ai'), $Grid)
}

function Write-FixtureSpawn([byte[]] $SpawnGraphId, [byte[]] $MarshTableId, [switch] $Truncate, [uint32] $SpawnLevelCount = 2) {
    $Graph = New-Bytes {
        param($Writer)
        $Writer.Write([byte] 10)
        $Writer.Write([uint16] 2)
        $Writer.Write([uint32] 0)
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
        $Writer.Write([byte[]]::new(84))
        foreach ($Guid in $CordonId, $MarshTableId) {
            $Writer.Write([uint32] 54)
            $Writer.Write([uint32] 10)
            $Writer.Write([uint32] 1)
            $Writer.Write([uint32] 2)
            $Writer.Write($Guid)
            $Writer.Write($GraphId)
            $Writer.Write([byte[]]::new(6))
        }
    }
    $Header = New-Bytes {
        param($Writer)
        $Writer.Write([uint32] 10)
        $Writer.Write($SpawnId)
        $Writer.Write($SpawnGraphId)
        $Writer.Write([uint32] 1)
        $Writer.Write($SpawnLevelCount)
    }
    $Spawn = New-Bytes {
        param($Writer)
        Write-Chunk $Writer 0 $Header
        foreach ($Chunk in 1..3) { Write-Chunk $Writer $Chunk ([byte[]] (0, 0, 0, 0)) }
        Write-Chunk $Writer 4 $Graph
    }
    if ($Truncate) { $Spawn = $Spawn[0..($Spawn.Length - 2)] }
    [IO.File]::WriteAllBytes((Join-Path $Root 'spawns/all.spawn'), $Spawn)
}

function Assert-Import([scriptblock] $Check, [string] $Description) {
    try {
        $Report = Get-CoopAnomalyImportEvidence $Root $Names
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
    Write-FixtureSpawn $GraphId $MarshId
    Assert-Import { param($R) $R.maps.Count -eq 2 -and $R.maps[0].levelId -eq 2 -and $R.maps[1].levelId -eq 9 -and $R.maps[1].status -ceq 'compatible' } 'Both maps should match their own graph records and cross tables.'
    Assert-Import { param($R) $R.files.Count -eq 2 -and $R.maps[0].files.Count -eq 6 -and $R.maps[0].files[0].sha256 -cmatch '^[0-9A-F]{64}$' } 'The manifest hashes the input files used by preflight.'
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

    Remove-Item -LiteralPath (Join-Path $Root 'levels/k00_marsh/level.geom')
    Assert-Import { param($R) $R.maps[0].status -ceq 'compatible' -and $R.maps[1].error -like '*level.geom*' } 'A missing geometry file cannot pass and preserves the other map result.'
    Write-FixtureLevel $Names[1] $MarshId

    $Definition = Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot 'W0.json') | ConvertFrom-Json
    function Invoke-CheckpointStep([string] $Name, [string] $Program, [string[]] $Arguments, [string] $WorkingDirectory, [int] $Seconds) {
        Assert-Result ($Name -ceq 'extract-anomaly-maps' -and $Program -like '*xrCompress.exe' -and $Arguments[0] -ceq '-unpack-selected') 'The import path invokes the built archive extractor.'
        Assert-Result ($Arguments[3] -ceq 'levels/l01_escape/' -and $Arguments[4] -ceq 'levels/k00_marsh/' -and
            $Arguments[5] -ceq 'spawns/all.spawn' -and $Arguments[6] -ceq 'gamemtl.xr' -and $Arguments[7] -ceq '--' -and
            $Arguments.Count -eq 10) 'Extraction selects both maps, the matched world spawn and materials from only the stock archives.'
        Assert-Result (Test-Path -LiteralPath (Join-Path $WorkingDirectory $Arguments[1]) -PathType Leaf) 'The extractor receives its isolated filesystem layout.'
        $Payload = New-Item -ItemType Directory -Path $Arguments[2]
        foreach ($Entry in 'levels', 'spawns', 'gamemtl.xr') {
            Copy-Item -LiteralPath (Join-Path $Root $Entry) -Destination $Payload.FullName -Recurse
        }
    }
    $Probe = (New-Item -ItemType Directory -Path (Join-Path $Root 'workspace')).FullName
    $Report = @{}
    $Outcome = Invoke-CoopAnomalyImport $Root $Definition.CoopImport $Probe (Join-Path $Probe 'bin')
    Assert-Result ($Outcome -ceq 'coop_anomaly_preflight_passed' -and $Report.import.evidence.maps.Count -eq 2 -and
        $Report.import.archives.Count -eq 2 -and $Report.import.stage -ceq 'binary preflight complete') 'The entry point stages both maps and reports the verified manifest.'
    Assert-Result (!(Test-Path -LiteralPath (Join-Path $Root 'gamedata'))) 'The donor filesystem remains untouched.'

    foreach ($Variant in @(@{ Wrong = $true; Error = '*spawn*graph*GUID*' }, @{ Wrong = $false; Error = '*chunk*boundary*' })) {
        Write-FixtureSpawn $(if ($Variant.Wrong) { $SpawnId } else { $GraphId }) $MarshId -Truncate:(!$Variant.Wrong)
        $Message = ''
        try { $null = Get-CoopAnomalyImportEvidence $Root $Names }
        catch { $Message = $_.Exception.Message }
        Assert-Result ($Message -like $Variant.Error) "Reject malformed shared input with $($Variant.Error). Received: $Message"
    }
}
finally { Remove-Item -LiteralPath $Root -Recurse -Force }

if ($Failures.Count) { throw ($Failures -join [Environment]::NewLine) }
Write-Host 'COOP-002 Anomaly import checks passed'

