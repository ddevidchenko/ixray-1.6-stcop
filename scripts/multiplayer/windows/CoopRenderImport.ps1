function Read-CoopCapture {
    param([string] $Path)

    $Name = Split-Path -Leaf $Path
    if (!(Test-Path -LiteralPath $Path -PathType Leaf)) { throw "Missing capture $Name." }
    $Reader = [IO.BinaryReader]::new([IO.File]::OpenRead($Path))
    try {
        $Header = $Reader.ReadBytes(18)
        if ($Header.Length -ne 18 -or $Header[0] -ne 0 -or $Header[1] -ne 0 -or $Header[2] -ne 2 -or
            $Header[16] -ne 32 -or $Header[17] -ne 40) { throw "Unexpected TGA header in $Name." }
        $Width = [BitConverter]::ToUInt16($Header, 12)
        $Height = [BitConverter]::ToUInt16($Header, 14)
        if (!$Width -or !$Height -or $Reader.BaseStream.Length -ne 18L + 4L * $Width * $Height) {
            throw "Incorrect TGA size for $Name."
        }

        $FirstColor = $Reader.ReadUInt32() -band 0xffffff
        $Columns = [Math]::Min(16, [int] $Width)
        $Rows = [Math]::Min(16, [int] $Height)
        for ($Row = 0; $Row -lt $Rows; ++$Row) {
            $Y = [long] [Math]::Floor(($Row + 0.5) * $Height / $Rows)
            for ($Column = 0; $Column -lt $Columns; ++$Column) {
                $X = [long] [Math]::Floor(($Column + 0.5) * $Width / $Columns)
                $Reader.BaseStream.Position = 18L + 4L * ($Y * $Width + $X)
                if (($Reader.ReadUInt32() -band 0xffffff) -ne $FirstColor) {
                    return [ordered] @{ name = $Name; width = $Width; height = $Height }
                }
            }
        }
        throw "The sampled pixels in $Name are uniform."
    }
    finally { $Reader.Dispose() }
}

function Get-CoopRenderedMapEvidence {
    param([string] $Log, [string] $Map, [string] $CaptureDirectory, [int] $Frames, [int] $CaptureEvery)

    $Evidence = [ordered] @{ status = 'failed'; error = $null; captures = @() }
    try {
        $Lines = $Log -split '\r?\n'
        if ($Log -cmatch '(?m)^COOP-002 preview: status=failed\b' -or $Lines -ccontains '~ [autotest] RESULT: FAIL') {
            throw 'The preview or autotest logged a failure.'
        }
        $Ready = [Array]::IndexOf($Lines, "COOP-002 preview: status=ready map=$Map renderer=r4")
        if ($Ready -lt 0) { throw "Missing ready record for the R4 preview of $Map." }
        if ([Array]::IndexOf($Lines, '~ [autotest] RESULT: PASS') -le $Ready) { throw 'Missing passing autotest verdict after map readiness.' }

        $Path = Join-Path $CaptureDirectory 'autotest.csv'
        $Rows = @(Import-Csv -LiteralPath $Path)
        if ($Rows.Count -ne $Frames) { throw "Expected $Frames measured frames." }
        for ($Frame = 0; $Frame -lt $Frames; ++$Frame) {
            $Row = $Rows[$Frame]
            if ($Row.frame -cne [string] $Frame) { throw "Missing or out-of-order frame $Frame." }
            if ($Frame % $CaptureEvery -ne 0) { continue }
            $StaticDraws = [uint32] 0
            if (![uint32]::TryParse($Row.static_dips, [ref] $StaticDraws) -or !$StaticDraws) {
                throw "Captured frame $Frame has no static draw calls."
            }
            $Evidence.captures += Read-CoopCapture (Join-Path $CaptureDirectory ('autotest_{0:D4}.tga' -f $Frame))
        }
        $Evidence.status = 'captured'
    }
    catch { $Evidence.error = $_.Exception.Message }
    return $Evidence
}

function New-CoopRenderArguments {
    param([string] $Map, [int] $Frames, [int] $Warmup, [int] $CaptureEvery, [int] $Timeout)

    '-r4', '-nosound', '-overlaypath', "coop-preview-$Map", "-compiled_map_probe=$Map", '-autotest',
        '-autotest_frames', [string] $Frames, '-autotest_warmup', [string] $Warmup,
        '-autotest_shot', [string] $CaptureEvery, '-autotest_timeout', [string] $Timeout
}

function Set-CoopPreviewLevelRoot {
    param([string] $Layout)

    $Alias = [regex]::new('(?m)^\$game_levels\$[ \t]*=[^\r\n]*')
    if ($Alias.Matches($Layout).Count -ne 1) { throw 'Expected a single $game_levels$ alias in the base runtime layout.' }
    return $Alias.Replace($Layout, '$$game_levels$$ = true | false | $$game_data$$ | imported-levels\')
}

function Initialize-CoopPreviewRuntime {
    param([string] $GameDataRoot, [string] $Payload, [string] $Workspace, $Config)

    $Install = Get-Item -LiteralPath $GameDataRoot
    if ($Install -isnot [IO.DirectoryInfo] -or ($Install.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw 'Use an existing physical IX-Ray Call of Pripyat game-data directory for -GameDataRoot.'
    }
    $InstallPrefix = [IO.Path]::TrimEndingDirectorySeparator($Install.FullName) + [IO.Path]::DirectorySeparatorChar
    if ($Workspace.StartsWith($InstallPrefix, [StringComparison]::OrdinalIgnoreCase) -or
        $Bundle.StartsWith($InstallPrefix, [StringComparison]::OrdinalIgnoreCase)) {
        throw 'Use workspace and results roots outside the game-data installation.'
    }
    $Runtime = (New-Item -ItemType Directory -Path (Join-Path $Workspace 'preview-runtime')).FullName
    $null = Copy-W0RuntimeAssets $Install.FullName $Runtime $Config
    $LayoutPath = Join-Path $Runtime 'fsgame.ltx'
    [IO.File]::WriteAllText($LayoutPath, (Set-CoopPreviewLevelRoot ([IO.File]::ReadAllText($LayoutPath))), [Text.Encoding]::ASCII)
    $GameData = [IO.Directory]::CreateDirectory((Join-Path $Runtime 'gamedata')).FullName
    Copy-Item -LiteralPath (Join-Path $Payload 'levels') -Destination (Join-Path $GameData 'imported-levels') -Recurse
    Copy-Item -LiteralPath (Join-Path $Payload 'gamemtl.xr') -Destination $GameData -Force

    $Textures = Join-Path $Payload 'textures'
    if (!(Test-Path -LiteralPath $Textures -PathType Container)) { throw 'The Anomaly archive extraction produced no textures.' }
    $Robocopy = (Get-Command robocopy -CommandType Application | Select-Object -First 1).Source
    $null = Invoke-CheckpointStep 'stage-anomaly-textures' $Robocopy @(
        $Textures, (Join-Path $GameData 'textures'), '/E', '/IS', '/IT', '/XJ', '/R:0', '/W:0', '/NFL', '/NDL', '/NP'
    ) $Bundle $Config.assetCopyTimeoutSeconds (0..7)
    return $Runtime
}

function Invoke-CoopRenderedImport {
    param([string] $Runtime, $Config, [string] $BinaryDirectory, [string[]] $Maps)

    $Report.import.stage = 'rendered preview'
    $Report.import.rendered = @(foreach ($Map in $Maps) {
        $LogRoot = "coop-preview-$Map"
        $null = New-Item -ItemType Directory -Path (Join-Path $Runtime $LogRoot)
        Set-Content -LiteralPath (Join-Path $Runtime "$LogRoot/user.ltx") -Encoding ascii -Value @('rs_fullscreen 0', 'vid_mode 1024x768')
        $Artifacts = (New-Item -ItemType Directory -Path (Join-Path $Bundle "rendered/$Map") -Force).FullName
        $Program = Join-Path $BinaryDirectory 'xrEngine.exe'
        $Arguments = @(New-CoopRenderArguments $Map $Config.frames $Config.warmupFrames $Config.captureEvery $Config.renderTimeoutSeconds)
        $ProcessError = $null
        try {
            $null = Invoke-CheckpointStep "preview-$Map" $Program $Arguments $Runtime ($Config.renderTimeoutSeconds + 30)
        }
        catch { $ProcessError = $_.Exception.Message }
        $EngineLog = Get-W0EngineLog $Runtime $LogRoot
        $CaptureDirectory = Join-Path $Runtime "$LogRoot/logs"
        $Log = ''
        if ($EngineLog) {
            Copy-Item -LiteralPath $EngineLog -Destination (Join-Path $Artifacts 'engine.log')
            $Log = Get-W0Log $EngineLog
        }
        if (Test-Path -LiteralPath $CaptureDirectory -PathType Container) {
            Get-ChildItem -LiteralPath $CaptureDirectory -File -Filter 'autotest*' | Copy-Item -Destination $Artifacts
        }
        $Evidence = Get-CoopRenderedMapEvidence $Log $Map $Artifacts $Config.frames $Config.captureEvery
        $Evidence.map = $Map
        $Evidence.artifacts = "rendered/$Map"
        if ($ProcessError) {
            $Evidence.status = 'failed'
            $Evidence.processError = $ProcessError
        }
        $Evidence
    })
    if ($Report.import.rendered.status -contains 'failed') { throw 'A rendered preview failed. See import.rendered and the per-map logs and captures.' }
    $Report.import.stage = 'captures ready for visual review'
    return 'coop_anomaly_rendered_captures_ready'
}

