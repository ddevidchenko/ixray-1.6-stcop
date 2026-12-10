#Requires -Version 7.4
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string] $GameDataRoot,
    [Parameter(Mandatory)][string] $BinaryDirectory,
    [Parameter(Mandatory)][string] $ArchiveTool,
    [ValidateRange(0, 1000)][int] $StartIndex = 0,
    [ValidateRange(2, 12)][double] $Distance = 5
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'W0Runtime.ps1')
. (Join-Path $PSScriptRoot 'CoopRenderedLan.ps1')
. (Join-Path $PSScriptRoot 'CoopRenderedStalkers.ps1')

function Read-MutantCheckpointStarts {
    param([string] $Path)
    $Reader = [IO.BinaryReader]::new([IO.File]::OpenRead($Path))
    try {
        $Stream = $Reader.BaseStream
        while ($Stream.Position + 8 -le $Stream.Length) {
            $Chunk = $Reader.ReadUInt32()
            $Size = $Reader.ReadUInt32()
            $End = $Stream.Position + $Size
            if ($End -gt $Stream.Length) { throw 'Truncated level.game chunk.' }
            # POINT_BASE + ptRPoint from LevelGameDef.h.
            if ($Chunk -ne 0x2000) { $Stream.Position = $End; continue }
            while ($Stream.Position + 8 -le $End) {
                $Index = $Reader.ReadUInt32()
                $Size = $Reader.ReadUInt32()
                $Next = $Stream.Position + $Size
                if ($Size -lt 28 -or $Next -gt $End -or ($Index -band 0x80000000u)) { throw 'Invalid respawn point.' }
                $X = $Reader.ReadSingle()
                $Y = $Reader.ReadSingle()
                $Z = $Reader.ReadSingle()
                $null = $Reader.ReadSingle()
                $Yaw = $Reader.ReadSingle()
                $null = $Reader.ReadSingle()
                $Team = $Reader.ReadByte()
                $Kind = $Reader.ReadByte()
                $Mode = $Reader.ReadUInt16()
                if ($Team -eq 0 -and $Kind -eq 0 -and ($Mode -band 2)) {
                    [pscustomobject] @{ X = $X; Y = $Y; Z = $Z; Yaw = $Yaw }
                }
                $Stream.Position = $Next
            }
            return
        }
        throw 'Missing respawn points in level.game.'
    }
    finally { $Reader.Dispose() }
}

function Test-MixedSurvivorBaseline {
    param([string] $Log, $Scope)
    if (!$Scope) { return $false }
    $Marker = [regex]::Escape("COOP-005a survivor replica owner=$($Scope.profile) body=$($Scope.body) generation=$($Scope.generation) profile=mp_actor legacy_name=0 physics=0")
    return $Log -cmatch "(?m)^$Marker\r?$"
}

function Get-MutantConcealmentEvidence {
    param([string] $Log, $Scope)
    $Prefix = [regex]::Escape("COOP-005a mutant visibility owner=$($Scope.profile) epoch=$($Scope.epoch) body=40 generation=4 life=4")
    $Transitions = [regex]::Matches($Log, "(?m)^$Prefix tick=(\d+) state=(\d+)\r?$")
    $Hidden = $Transitions | Where-Object { $_.Groups[2].Value -ceq '32' } | Select-Object -First 1
    if (!$Hidden) { return }
    $Reveal = $Transitions | Where-Object { $_.Index -gt $Hidden.Index -and $_.Groups[2].Value -ceq '0' } | Select-Object -First 1
    if (!$Reveal) { return }
    $HideTick = [uint32] $Hidden.Groups[1].Value
    $RevealTick = [uint32] $Reveal.Groups[1].Value
    $Draws = @(Get-CoopStalkerDraws $Log $Scope 'mutant')
    if (!($Draws | Where-Object { $_.tick -lt $HideTick -and !$_.dead }) -or
        ($Draws | Where-Object { $_.tick -ge $HideTick -and $_.tick -lt $RevealTick }) -or
        !($Draws | Where-Object { $_.tick -ge $RevealTick -and !$_.dead })) { return }
    return @{ hiddenTick = $HideTick; revealedTick = $RevealTick }
}

$Map = 'mp_atp'
$Source = (Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path
$Install = (Resolve-Path -LiteralPath $GameDataRoot).Path
$Bin = (Resolve-Path -LiteralPath $BinaryDirectory).Path
$Archive = Join-Path $Install "mp/$Map.db"
$Revision = (git -C $Source rev-parse HEAD).Trim()
$Run = [DateTimeOffset]::UtcNow.ToString('yyyyMMddTHHmmssfffZ')
$Bundle = (New-Item -ItemType Directory -Force -Path (Join-Path $Source "build/test-results/multiplayer/$Revision/$Run-mutant")).FullName
$Runtime = (New-Item -ItemType Directory -Path (Join-Path $Bundle 'runtime')).FullName
$null = New-Item -ItemType Directory -Path (Join-Path $Bundle 'logs')
$Report = [ordered] @{ revision = $Revision; runtime = [ordered] @{ map = $Map; stage = 'staging'; processes = @(); timedOut = $false } }
$Children = @()
Write-Host "Mutant rendering evidence will go to $Bundle"
try {
    & $ArchiveTool -unpack-selected (Join-Path $Install 'fsgame.ltx') (Join-Path $Bundle 'metadata') "levels/$Map/level.game" -- $Archive
    if ($LASTEXITCODE) { throw 'Unable to extract the stock map respawn markers.' }
    $Starts = @(Read-MutantCheckpointStarts (Join-Path $Bundle "metadata/levels/$Map/level.game"))
    if ($StartIndex -ge $Starts.Count) { throw 'The selected authored spawn marker does not exist.' }
    $Start = $Starts[$StartIndex]
    $Report.runtime.startIndex = $StartIndex
    $Report.runtime.archiveSha256 = (Get-FileHash -LiteralPath $Archive -Algorithm SHA256).Hash
    $Report.runtime.binarySha256 = [ordered] @{}
    foreach ($Binary in 'xrGame.dll', 'xrEngine.exe', 'xrRender_R2.dll', 'CoopCoordinator.exe', 'TestCoopCoordinator.exe') {
        $Report.runtime.binarySha256[$Binary] = (Get-FileHash -LiteralPath (Join-Path $Bin $Binary) -Algorithm SHA256).Hash
    }

    $FileSystem = Get-Content -LiteralPath (Join-Path $Source 'fsgame.ltx') -Raw
    $Mounted = '(?m)^(\$(?:game_arch_mp|arch_dir_levels|arch_dir_localization|arch_dir_patches|arch_dir_resources)\$\s*=\s*[^|]*\|[^|]*\|)\s*\$fs_root\$(?=\s*\|)'
    $FileSystem = [regex]::Replace($FileSystem, $Mounted, [Text.RegularExpressions.MatchEvaluator] {
        param($Match)
        return $Match.Groups[1].Value + ' ' + $Install.TrimEnd('\') + '\'
    })
    Set-Content -LiteralPath (Join-Path $Runtime 'fsgame.ltx') -Value $FileSystem -Encoding ascii
    & robocopy (Join-Path $Install 'gamedata') (Join-Path $Runtime 'gamedata') /E /XJ /R:0 /W:0 /NFL /NDL /NP |
        Set-Content -LiteralPath (Join-Path $Bundle 'logs/staging.log')
    if ($LASTEXITCODE -gt 7) { throw 'Unable to stage loose game data.' }
    Copy-Item -LiteralPath (Join-Path $Source '.xrignore') -Destination $Runtime
    @('[coop_mutant_bodies]', '19 = monsters\mutant_boar\mutant_boar.ogf', '',
        '[coop_mutant_animation_32]', 'idle = stand_idle_0',
        'locomotion_3 = stand_walk_fwd_0', 'death = stand_lie_down_0') |
        Set-Content -LiteralPath (Join-Path $Runtime 'gamedata/configs/coop_mutant_checkpoint.ltx') -Encoding ascii
    Add-Content -LiteralPath (Join-Path $Runtime 'gamedata/configs/system.ltx') -Value @('', '#include "coop_mutant_checkpoint.ltx"') -Encoding ascii
    $Anchor = @($Start.X, $Start.Y, $Start.Z, ($Start.X - [Math]::Sin($Start.Yaw) * $Distance),
        ($Start.Y - 0.6), ($Start.Z + [Math]::Cos($Start.Yaw) * $Distance), $Start.Yaw) |
        ForEach-Object { $_.ToString([Globalization.CultureInfo]::InvariantCulture) }
    Set-Content -LiteralPath (Join-Path $Runtime 'coop-mutant-checkpoint.txt') -Value ($Anchor -join ' ') -Encoding ascii

    $Worker = Join-Path $Bin 'TestCoopCoordinator.exe'
    $Coordinator = Start-W0Process 'coordinator' (Join-Path $Bin 'CoopCoordinator.exe') @(
        '--listen', '127.0.0.1', '0', '--run-for-ms', '260000', '--map-version', '1.0', ('"' + $Worker + '"'), $Map) $Runtime -Standalone
    $Children += $Coordinator
    $Listener = '(?m)^COOP-003 coordinator phase=ready port=(\d+) workers=1\r?$'
    $Output = Join-Path $Bundle $Coordinator.entry.stdout
    Wait-W0Evidence 'fixture connection' 12 { (Get-W0Log $Output) -cmatch $Listener } $Children
    $Port = [int] [regex]::Match((Get-W0Log $Output), $Listener).Groups[1].Value
    $OpenClient = {
        param([string] $Name)
        $Key = [guid]::NewGuid().ToString('N')
        $Flags = @('-r2', '-coop_rendered_mutant_probe', '-start', "client(coop/127.0.0.1:$Port/$Key)")
        Start-W0Process $Name (Join-Path $Bin 'xrEngine.exe') $Flags $Runtime @('rs_device_active on', 'vid_mode 800x600')
    }
    $ReadClient = {
        param($Child)
        $Path = Get-W0EngineLog $Runtime $Child.root
        if ($Path) { Get-W0Log $Path } else { '' }
    }

    $First = & $OpenClient 'client-a'
    $Children += $First
    $Observed = @{}
    Wait-W0Evidence 'client A binds the mixed baseline without a legacy survivor name' 35 {
        $Log = & $ReadClient $First
        $Observed.first = Get-CoopRenderedReady $Log $Map
        return Test-MixedSurvivorBaseline $Log $Observed.first
    } $Children
    Wait-W0Evidence 'client A renders a live and dead mutant' 80 {
        $Log = & $ReadClient $First
        $Observed.first = Get-CoopRenderedReady $Log $Map
        $Observed.death = Get-CoopStalkerDeath $Log $Observed.first 'mutant'
        return $null -ne $Observed.death
    } $Children
    $Observed.concealment = Get-MutantConcealmentEvidence (& $ReadClient $First) $Observed.first
    if (!$Observed.concealment) { throw 'The live, hidden and revealed draw submissions do not match the visibility transitions.' }

    $Second = & $OpenClient 'client-b'
    $Children += $Second
    Wait-W0Evidence 'both clients draw the same late-joined corpse' 65 {
        $SecondLog = & $ReadClient $Second
        $Observed.second = Get-CoopRenderedReady $SecondLog $Map
        $Observed.shared = Get-CoopStalkerEvidence (& $ReadClient $First) $SecondLog $Observed.first $Observed.second $Observed.death 'mutant'
        return (Test-MixedSurvivorBaseline $SecondLog $Observed.second) -and $null -ne $Observed.shared
    } $Children
    $Report.runtime.evidence = $Observed
    $Report.runtime.stage = 'passed'
}
finally {
    try { Complete-W0Processes $Children $Runtime }
    finally {
        $Report | ConvertTo-Json -Depth 12 | Set-Content -LiteralPath (Join-Path $Bundle 'report.json') -Encoding utf8
    }
}
Write-Host 'Native mutant rendering checkpoint passed.'
exit 0
