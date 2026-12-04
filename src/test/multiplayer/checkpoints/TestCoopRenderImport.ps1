#Requires -Version 7.4
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '../../../../scripts/multiplayer/windows/CoopRenderImport.ps1')

$Failures = [Collections.Generic.List[string]]::new()
$Fixture = Join-Path ([IO.Path]::GetTempPath()) ('coop-render-' + [guid]::NewGuid().ToString('N'))

function Assert-Result([bool] $Condition, [string] $Description) {
    if (!$Condition) { $Failures.Add($Description) }
}

function Write-Capture([string] $Name, [switch] $Uniform, [switch] $Border) {
    $Side = if ($Border) { 32 } else { 4 }
    $Image = [byte[]]::new(18 + $Side * $Side * 4)
    $Image[2] = 2
    $Image[12] = $Image[14] = $Side
    $Image[16] = 32
    $Image[17] = 40
    for ($Pixel = 0; $Pixel -lt $Side * $Side; ++$Pixel) {
        $Image[18 + $Pixel * 4 + 3] = 255
        if (!$Uniform -and (!$Border -or $Pixel % 4 -eq 1)) { $Image[18 + $Pixel * 4] = $Pixel % 255 }
    }
    [IO.File]::WriteAllBytes((Join-Path $Fixture $Name), $Image)
}

try {
    $null = [IO.Directory]::CreateDirectory($Fixture)
    $Map = 'k00_marsh'
    $Ready = "COOP-002 preview: status=ready map=$Map renderer=r4"
    $Passed = '~ [autotest] RESULT: PASS'
    $Log = "$Ready`r`n$Passed"
    $CsvPath = Join-Path $Fixture 'autotest.csv'
    $Csv = @(
        'frame,calc_ms,dump_ms,total_ms,calls,verts,polys,static_dips,hash'
        '0,1.0,1.0,2.0,4,6,2,1,00000100'
        '1,1.0,1.0,2.0,4,6,2,1,00000101'
        '2,1.0,1.0,2.0,4,6,2,1,00000102'
    )
    $Csv | Set-Content -LiteralPath $CsvPath
    Write-Capture 'autotest_0000.tga'
    Write-Capture 'autotest_0002.tga'
    $Result = Get-CoopRenderedMapEvidence $Log $Map $Fixture 3 2
    Assert-Result ($Result.status -ceq 'captured' -and $Result.captures.Count -eq 2) 'The named map, static scene draws and two valid captures pass.'
    Assert-Result ((Get-CoopRenderedMapEvidence $Passed $Map $Fixture 3 2).error -like '*ready*') 'Autotest success alone cannot establish map readiness.'
    Assert-Result ((Get-CoopRenderedMapEvidence ($Log.Replace($Map, 'l01_escape')) $Map $Fixture 3 2).error -like '*ready*') 'A capture of another map cannot pass.'
    Assert-Result ((Get-CoopRenderedMapEvidence ($Log.Replace('r4', 'r2')) $Map $Fixture 3 2).error -like '*ready*') 'A renderer fallback cannot pass.'
    Assert-Result ((Get-CoopRenderedMapEvidence "$Log`nCOOP-002 preview: status=failed map=$Map" $Map $Fixture 3 2).error -like '*failure*') 'A native failure overrides older readiness.'
    Assert-Result ((Get-CoopRenderedMapEvidence "$Passed`n$Ready" $Map $Fixture 3 2).error -like '*verdict*') 'A verdict must follow the matching map load.'

    ($Csv -replace ',1,00000', ',0,00000') | Set-Content -LiteralPath $CsvPath
    Assert-Result ((Get-CoopRenderedMapEvidence $Log $Map $Fixture 3 2).error -like '*static*') 'A frame without static level geometry cannot pass.'
    @($Csv[0], $Csv[1], $Csv[1], $Csv[3]) | Set-Content -LiteralPath $CsvPath
    Assert-Result ((Get-CoopRenderedMapEvidence $Log $Map $Fixture 3 2).error -like '*frame*') 'Duplicate frame indices cannot pass.'
    $Csv | Set-Content -LiteralPath $CsvPath

    Write-Capture 'autotest_0002.tga' -Border
    Assert-Result ((Get-CoopRenderedMapEvidence $Log $Map $Fixture 3 2).status -ceq 'captured') 'Capture sampling covers different rows and columns when the image width aligns with a flat stride.'
    Write-Capture 'autotest_0002.tga' -Uniform
    Assert-Result ((Get-CoopRenderedMapEvidence $Log $Map $Fixture 3 2).error -like '*uniform*') 'Uniform color output cannot pass.'
    Write-Capture 'autotest_0002.tga'
    $DamagedPath = Join-Path $Fixture 'autotest_0002.tga'
    $Damaged = [IO.File]::ReadAllBytes($DamagedPath)
    [IO.File]::WriteAllBytes($DamagedPath, $Damaged[0..($Damaged.Length - 2)])
    Assert-Result ((Get-CoopRenderedMapEvidence $Log $Map $Fixture 3 2).error -like '*size*') 'A partial capture cannot pass.'
    Write-Capture 'autotest_0002.tga'
    Remove-Item -LiteralPath (Join-Path $Fixture 'autotest_0000.tga')
    Assert-Result ((Get-CoopRenderedMapEvidence $Log $Map $Fixture 3 2).error -like '*0000*') 'Readback must produce the expected named frames.'

    $Arguments = @(New-CoopRenderArguments $Map 3 10 2 120)
    Assert-Result ($Arguments -ccontains "-compiled_map_probe=$Map" -and $Arguments -ccontains '-r4' -and
        $Arguments -ccontains '-autotest' -and $Arguments -cnotcontains '-start') 'Probe launch selects native scene preview and avoids the gameplay startup.'

    $OriginalAlias = '$game_levels$ = true | false | $game_data$ | levels\'
    $SeparateAlias = '$game_levels$ = true | false | $game_data$ | imported-levels\'
    $Unrelated = '$game_textures$ = true | true | $game_data$ | textures\'
    Assert-Result ((Set-CoopPreviewLevelRoot "$OriginalAlias`r`n$Unrelated") -ceq "$SeparateAlias`r`n$Unrelated") 'Only the map alias changes. Base runtime archives cannot satisfy a map load under the isolated alias.'
    foreach ($Layout in $Unrelated, "$OriginalAlias`n$OriginalAlias") {
        $Rejected = $false
        try { $null = Set-CoopPreviewLevelRoot $Layout }
        catch { $Rejected = $true }
        Assert-Result $Rejected 'Missing and duplicate map aliases fail staging.'
    }

    $Bundle = [IO.Directory]::CreateDirectory((Join-Path $Fixture 'bundle')).FullName
    $Runtime = [IO.Directory]::CreateDirectory((Join-Path $Fixture 'runtime')).FullName
    $Report = @{ import = @{} }
    $Attempts = [Collections.Generic.List[string]]::new()
    $Config = @{ frames = 3; warmupFrames = 10; captureEvery = 2; renderTimeoutSeconds = 120 }
    $FixtureLog = $Log
    function Invoke-CheckpointStep([string] $Name, [string] $Program, [string[]] $Arguments, [string] $WorkingDirectory, [int] $Timeout) {
        $Attempts.Add($Name)
        if ($Name -ceq 'preview-l01_escape') { throw 'Synthetic engine process exited with code 1.' }
        Assert-Result ($Arguments -ccontains '-compiled_map_probe=k00_marsh' -and $Timeout -eq 150) 'Each preview has a map-specific argument and a native process deadline above autotest.'
        $Logs = [IO.Directory]::CreateDirectory((Join-Path $WorkingDirectory 'coop-preview-k00_marsh/logs')).FullName
        $Csv | Set-Content -LiteralPath (Join-Path $Logs 'autotest.csv')
        Write-Capture 'autotest_0000.tga'
        Copy-Item -LiteralPath (Join-Path $Fixture 'autotest_0000.tga'), (Join-Path $Fixture 'autotest_0002.tga') -Destination $Logs
        Set-Content -LiteralPath (Join-Path $Logs 'fixture.log') -Value $FixtureLog
    }
    function Get-W0EngineLog([string] $Root, [string] $Overlay) {
        $Candidate = Join-Path $Root "$Overlay/logs/fixture.log"
        if (Test-Path -LiteralPath $Candidate -PathType Leaf) { $Candidate }
    }
    function Get-W0Log([string] $Path) { Get-Content -Raw -LiteralPath $Path }
    $Failure = ''
    try { $null = Invoke-CoopRenderedImport $Runtime $Config 'bin' @('l01_escape', 'k00_marsh') }
    catch { $Failure = $_.Exception.Message }
    Assert-Result ($Failure -like '*import.rendered*' -and $Attempts.Count -eq 2) 'The runner still attempts the second map after the first process fails.'
    Assert-Result ($Report.import.rendered[0].processError -like '*code 1*' -and $Report.import.rendered[1].status -ceq 'captured' -and
        (Test-Path -LiteralPath (Join-Path $Bundle 'rendered/k00_marsh/autotest_0002.tga') -PathType Leaf)) 'Failure diagnostics and successful per-map captures are collected together.'
}
finally { Remove-Item -LiteralPath $Fixture -Recurse -Force }

if ($Failures.Count) { throw ($Failures -join [Environment]::NewLine) }
Write-Host 'COOP-002 rendered map evidence checks passed'

