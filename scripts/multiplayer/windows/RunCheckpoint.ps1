#Requires -Version 7.4

[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [ValidatePattern('^[0-9a-fA-F]{40}$')]
    [string] $Revision,

    [ValidateSet('Portable', 'Peers', 'BaselineBuild', 'BaselineRuntime', 'CoopImport', 'CoopRenderImport', 'CoopTwoMap')]
    [string] $Mode = 'Portable',

    [string] $ResultsRoot,
    [string] $GameDataRoot,
    [ValidatePattern('^[a-z0-9_-]{1,63}$')]
    [string] $Map,
    [ValidateSet('Join', 'ListenerFailure', 'Observe', 'MapAuthority', 'MapObjects', 'RenderedMapLifecycle', 'ActorPresentation', 'MapWorker', 'MapWorkerEvents', 'MapWorkerCombat', 'MapWorkerStalkerCombat', 'MapWorkerMutantMelee', 'MapWorkerGrenade', 'MapWorkerAnomalyDamage', 'MapWorkerEncounter', 'MapWorkerActors', 'MapWorkerSnapshot', 'StalkerNavigation', 'StalkerGameplay', 'CoopLanHost', 'CoopLanGuests', 'CoopRenderedStalkers')]
    [string] $RuntimeCase = 'Join',
    [string] $StalkerProfiles,
    [ValidateSet('None', 'MissingGrid', 'MissingPackage', 'CorruptPackage')]
    [string] $NavigationFault = 'None',
    [switch] $Shipping,
    [string] $LanHostAddress,
    [string] $LanGuestAddress,
    [ValidateRange(1, 65535)][int] $LanPort = 5445,
    [switch] $WanIsolated,
    [string] $AnomalyRoot,
    [ValidateCount(0, 2)][ValidatePattern('^[a-z0-9_-]{1,63}$')][string[]] $NativeMaps = @(),
    [switch] $NativeSnapshots,
    [switch] $NativeGameplay,
    [switch] $NativeRestart,
    [switch] $NativeListener,
    [switch] $NativeAdmission,
    [switch] $NativeReplication,
    [switch] $NativeRenderedLan,
    [ValidateSet('Reunion', 'Rollback', 'Recovery')]
    [string] $NativeRenderedTravel,
    [ValidateRange(1, 4294967295)]
    [uint32[]] $NativePortalArrivals = @(),
    [string] $WorkspaceRoot
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$LanCase = $RuntimeCase -in @('CoopLanHost', 'CoopLanGuests')
$RenderedStalkerCase = $RuntimeCase -eq 'CoopRenderedStalkers'
if ($RenderedStalkerCase -and ($Mode -ne 'BaselineRuntime' -or !$GameDataRoot -or !$Map -or !$StalkerProfiles)) {
    throw 'CoopRenderedStalkers requires BaselineRuntime, -GameDataRoot, -Map and -StalkerProfiles.'
}
if (!$RenderedStalkerCase -and $StalkerProfiles) {
    throw '-StalkerProfiles requires -RuntimeCase CoopRenderedStalkers.'
}
if ($LanCase -and ($Mode -ne 'BaselineRuntime' -or !$LanHostAddress -or !$LanGuestAddress -or !$WanIsolated)) {
    throw 'CoopLanHost and CoopLanGuests require BaselineRuntime, both LAN IPv4 addresses and -WanIsolated.'
}
if (!$LanCase -and ($LanHostAddress -or $LanGuestAddress -or $WanIsolated -or $PSBoundParameters.ContainsKey('LanPort'))) {
    throw 'LAN options require -RuntimeCase CoopLanHost or CoopLanGuests.'
}
$NativeTwoMap = $Mode -eq 'CoopTwoMap' -and $NativeMaps.Count -eq 2
if (($NativeMaps.Count -and !$NativeTwoMap) -or ($NativeTwoMap -and (!$GameDataRoot -or $NativeMaps[0] -ieq $NativeMaps[1]))) {
    throw '-NativeMaps needs CoopTwoMap, two distinct W1 maps and -GameDataRoot.'
}
if ($NativeSnapshots -and !$NativeTwoMap) { throw '-NativeSnapshots requires the native two-map checkpoint.' }
if ($NativeRestart -and (!$NativeTwoMap -or $NativeSnapshots)) { throw '-NativeRestart requires the native two-map checkpoint on its own.' }
$CoordinatorCases = @(@($NativeListener, $NativeAdmission, $NativeReplication) | Where-Object { $_ })
$CoordinatorProbe = $CoordinatorCases.Count -gt 0
if ($CoordinatorProbe -and (!$NativeTwoMap -or $NativeSnapshots -or $NativeRestart -or $CoordinatorCases.Count -ne 1)) {
    throw 'Select one of -NativeListener, -NativeAdmission or -NativeReplication with the native two-map checkpoint.'
}
if ($NativeGameplay -and (!$NativeTwoMap -or $NativeSnapshots -or $NativeRestart -or $CoordinatorProbe)) {
    throw '-NativeGameplay requires the native two-map checkpoint on its own.'
}
if ($NativeRenderedLan -and (!$NativeTwoMap -or $NativeSnapshots -or $NativeRestart -or $CoordinatorProbe -or $NativeGameplay)) {
    throw '-NativeRenderedLan requires the native two-map checkpoint on its own.'
}
if ($NativeRenderedTravel -and (!$NativeTwoMap -or $NativeSnapshots -or $NativeRestart -or $CoordinatorProbe -or $NativeGameplay -or $NativeRenderedLan)) {
    throw '-NativeRenderedTravel requires the native two-map checkpoint on its own.'
}
if (($NativeRenderedTravel -and $NativePortalArrivals.Count -ne 2) -or (!$NativeRenderedTravel -and $NativePortalArrivals.Count)) {
    throw '-NativeRenderedTravel requires exactly two -NativePortalArrivals in destination, source order.'
}
$NativeMaps = @($NativeMaps | ForEach-Object { $_.ToLowerInvariant() })
$ImportMode = !$NativeTwoMap -and $Mode -in @('CoopImport', 'CoopRenderImport', 'CoopTwoMap')
if ($ImportMode -ne [bool] $AnomalyRoot) {
    throw 'Use -AnomalyRoot with CoopImport, CoopRenderImport or the donor-data CoopTwoMap run.'
}
if ($Mode -eq 'CoopRenderImport' -and !$GameDataRoot) {
    throw 'CoopRenderImport requires an IX-Ray Call of Pripyat base installation as -GameDataRoot.'
}
if ($RuntimeCase -in @('StalkerGameplay', 'MapAuthority', 'MapObjects', 'RenderedMapLifecycle', 'ActorPresentation', 'MapWorker', 'MapWorkerEvents', 'MapWorkerCombat', 'MapWorkerStalkerCombat', 'MapWorkerMutantMelee', 'MapWorkerGrenade', 'MapWorkerAnomalyDamage', 'MapWorkerEncounter', 'MapWorkerActors', 'MapWorkerSnapshot') -and $Mode -ne 'BaselineRuntime') {
    throw "-RuntimeCase $RuntimeCase requires -Mode BaselineRuntime."
}
if (($NavigationFault -ne 'None' -or $Shipping) -and ($Mode -ne 'BaselineRuntime' -or $RuntimeCase -ne 'StalkerNavigation')) {
    throw '-NavigationFault and -Shipping require -Mode BaselineRuntime -RuntimeCase StalkerNavigation.'
}
. (Join-Path $PSScriptRoot 'W0Evidence.ps1')

function Invoke-CheckpointStep {
    param(
        [string] $Name,
        [string] $Program,
        [string[]] $Arguments,
        [string] $WorkingDirectory,
        [int] $TimeoutSeconds,
        [int[]] $ExpectedExitCodes = @(0)
    )

    $Step = [ordered] @{
        name = $Name
        program = $Program
        arguments = $Arguments
        exitCode = $null
        timedOut = $false
        stdout = "logs/$Name.stdout.log"
        stderr = "logs/$Name.stderr.log"
    }
    $Report.steps.Add($Step)

    $Process = [System.Diagnostics.Process]::new()
    $Process.StartInfo.FileName = $Program
    $Process.StartInfo.WorkingDirectory = $WorkingDirectory
    $Process.StartInfo.UseShellExecute = $false
    $Process.StartInfo.RedirectStandardOutput = $true
    $Process.StartInfo.RedirectStandardError = $true
    foreach ($Argument in $Arguments) {
        $Process.StartInfo.ArgumentList.Add($Argument)
    }

    $Started = $false
    $Stdout = $null
    $Stderr = $null
    try {
        Write-Host "W0 $Name"
        $Stdout = [System.IO.File]::Create((Join-Path $Bundle $Step.stdout))
        $Stderr = [System.IO.File]::Create((Join-Path $Bundle $Step.stderr))
        $Started = $Process.Start()
        $Output = $Process.StandardOutput.BaseStream.CopyToAsync($Stdout)
        $Errors = $Process.StandardError.BaseStream.CopyToAsync($Stderr)

        if (!$Process.WaitForExit($TimeoutSeconds * 1000)) {
            $Step.timedOut = $true
            throw "$Name exceeded its $TimeoutSeconds-second deadline."
        }
        $Step.exitCode = $Process.ExitCode
        if (![System.Threading.Tasks.Task]::WaitAll(@($Output, $Errors), 5000)) {
            throw "$Name exited but its output streams did not close."
        }
        if ($Step.exitCode -notin $ExpectedExitCodes) {
            throw "$Name exited with code $($Step.exitCode). See $($Step.stdout) and $($Step.stderr)."
        }
    }
    finally {
        if ($Started -and !$Process.HasExited) {
            try {
                $Process.Kill($true)
                [void] $Process.WaitForExit(5000)
            }
            catch [System.InvalidOperationException] {
                if (!$Process.HasExited) {
                    throw
                }
            }
        }
        $Process.Dispose()
        if ($Stdout) { $Stdout.Dispose() }
        if ($Stderr) { $Stderr.Dispose() }
    }

    return $Step
}

function Read-CheckpointTest {
    param([string] $Path, [string] $Name)

    [xml] $Results = Get-Content -Raw -LiteralPath $Path
    $Cases = $Results.SelectNodes('/testsuite/testcase')
    if ($Cases.Count -ne 1 -or $Cases.Item(0).GetAttribute('name') -cne $Name) {
        throw "Expected exactly one result for $Name in $Path."
    }
    return $Cases.Item(0)
}

function Invoke-AssertedCTest {
    param([string] $CTest, [string[]] $Arguments, [string] $Source, [int] $TimeoutSeconds, $Test)

    $Pattern = '^' + [regex]::Escape($Test.name) + '$'
    $Results = Join-Path $Bundle "$($Test.step).xml"
    $null = Invoke-CheckpointStep $Test.step $CTest ($Arguments + @('-R', $Pattern, '--output-junit', $Results)) $Source $TimeoutSeconds
    $Result = Read-CheckpointTest $Results $Test.name
    $Output = $Result.SelectSingleNode('system-out')
    if ($Result.GetAttribute('status') -cne 'run' -or !$Output -or
        ($Output.InnerText -split '\r?\n') -cnotcontains $Test.successMessage) {
        throw "$($Test.name) did not report completion. See $($Test.step).xml."
    }
}

$ControllerRoot = (Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path
$Revision = $Revision.ToLowerInvariant()
if (!$ResultsRoot) {
    $ResultsRoot = Join-Path $ControllerRoot 'build/test-results/multiplayer'
}
if (!$WorkspaceRoot) {
    $WorkspaceRoot = Join-Path $ControllerRoot 'build/w0'
}
$RunSuffix = [guid]::NewGuid().ToString('N').Substring(0, 8)
$RunId = (Get-Date -AsUTC -Format 'yyyyMMddTHHmmss') + '-' + $RunSuffix
$Bundle = (New-Item -ItemType Directory -Path (Join-Path $ResultsRoot "$Revision/$RunId/logs") -Force).Parent.FullName
$ReportPath = Join-Path $Bundle 'report.json'
$Report = [ordered] @{
    checkpoint = 'W0'
    mode = $Mode
    requestedRevision = $Revision
    actualRevision = $null
    configuration = $null
    workspaceDirectory = $null
    buildDirectory = $null
    workItems = @()
    platform = [System.Runtime.InteropServices.RuntimeInformation]::OSDescription
    architecture = [System.Runtime.InteropServices.RuntimeInformation]::OSArchitecture.ToString()
    powerShellVersion = $PSVersionTable.PSVersion.ToString()
    status = 'failed'
    error = $null
    steps = [System.Collections.Generic.List[object]]::new()
}

try {
    $DefinitionPath = 'src/test/multiplayer/checkpoints/W0.json'
    $Git = (Get-Command git -CommandType Application | Select-Object -First 1).Source
    $CMake = (Get-Command cmake -CommandType Application | Select-Object -First 1).Source
    if ($Mode -in @('Portable', 'Peers')) {
        $CTest = (Get-Command ctest -CommandType Application | Select-Object -First 1).Source
    }

    $null = New-Item -ItemType Directory -Path $WorkspaceRoot -Force
    $Workspace = (New-Item -ItemType Directory -Path (Join-Path $WorkspaceRoot $RunSuffix)).FullName
    $Report.workspaceDirectory = $Workspace
    $Source = (New-Item -ItemType Directory -Path (Join-Path $Workspace 's')).FullName
    $Build = Join-Path $Workspace 'b'
    $Report.buildDirectory = $Build
    Write-Host "W0 workspace $Workspace"

    $GitDeadline = 900
    $null = Invoke-CheckpointStep 'init' $Git @('init', '--quiet', '--template=') $Source 30
    $null = Invoke-CheckpointStep 'fetch' $Git @('fetch', '--no-tags', '--no-recurse-submodules', '--depth=1', '--', $ControllerRoot, $Revision) $Source $GitDeadline
    $null = Invoke-CheckpointStep 'checkout' $Git @('-c', 'core.longpaths=true', 'checkout', '--detach', 'FETCH_HEAD') $Source $GitDeadline
    $Head = Invoke-CheckpointStep 'verify-revision' $Git @('rev-parse', 'HEAD') $Source 30
    $Report.actualRevision = (Get-Content -Raw -LiteralPath (Join-Path $Bundle $Head.stdout)).Trim()
    if ($Report.actualRevision -cne $Revision) {
        throw "Expected revision $Revision but checked out $($Report.actualRevision)."
    }
    $Status = Invoke-CheckpointStep 'verify-clean' $Git @('-c', 'core.longpaths=true', 'status', '--porcelain=v1', '--untracked-files=all') $Source $GitDeadline
    if ((Get-Item -LiteralPath (Join-Path $Bundle $Status.stdout)).Length -ne 0) {
        throw 'Validation checkout is dirty.'
    }

    $Definition = Get-Content -Raw -LiteralPath (Join-Path $Source $DefinitionPath) | ConvertFrom-Json
    if ($Definition.id -cne $Report.checkpoint) {
        throw "Expected checkpoint $($Report.checkpoint) in $DefinitionPath."
    }
    $Config = $Definition.$Mode
    $Report.configuration = $Config.configuration
    $Report.workItems = $Config.workItems

    if ($Mode -in @('Peers', 'BaselineBuild', 'BaselineRuntime')) {
        $EngineBuild = if ($Mode -eq 'BaselineRuntime') { $Definition.BaselineBuild } else { $Config }
        $EngineConfiguration = if ($Shipping) { 'Shipping' } else { $EngineBuild.configuration }
        $Report.configuration = $EngineConfiguration
        if ($Mode -eq 'BaselineRuntime') {
            if ($RuntimeCase -eq 'StalkerGameplay' -and !$Config.PSObject.Properties['stalkerGameplay']) {
                throw 'The requested revision has no W1 stalker gameplay scenario definition.'
            }
            $RuntimeScripts = if ($LanCase -or $RenderedStalkerCase) { Join-Path $Source 'scripts/multiplayer/windows' } else { $PSScriptRoot }
            . (Join-Path $RuntimeScripts 'W0Runtime.ps1')
            if ($LanCase) {
                . (Join-Path $RuntimeScripts 'W0Evidence.ps1')
                . (Join-Path $RuntimeScripts 'CoopLan.ps1')
                $Report.workItems = $Config.coopLan.workItems
                $null = New-CoopLanCommands $Map $LanHostAddress $LanGuestAddress $LanPort
                if (!$IsWindows -or [Console]::IsInputRedirected) { throw 'The LAN probe requires an interactive Windows PowerShell terminal.' }
                if ($RuntimeCase -eq 'CoopLanHost') { Confirm-CoopLanInterfaces $LanHostAddress $LanGuestAddress }
                else { Confirm-CoopLanInterfaces $LanGuestAddress $LanHostAddress }
            }
            if ($RenderedStalkerCase) {
                if (!$Config.PSObject.Properties['coopRenderedStalkers']) {
                    throw 'The requested revision has no rendered stalker checkpoint definition.'
                }
                $Report.workItems = $Config.coopRenderedStalkers.workItems
                . (Join-Path $RuntimeScripts 'CoopRenderedLan.ps1')
                . (Join-Path $RuntimeScripts 'CoopRenderedStalkers.ps1')
                . (Join-Path $RuntimeScripts 'CoopTwoMap.ps1')
            }
            $RuntimeRoot = Initialize-W0Runtime $GameDataRoot $Map $Config $Workspace -StalkerProfiles $StalkerProfiles
        }
        $Configure = @('-S', $Source, '-B', $Build, '-A', 'x64', '-DIXRAY_MP=ON', '-DIXRAY_MP_SQL=OFF')
        if ($Shipping) { $Configure += '-DDEVIXRAY_ENABLE_SHIPPING=ON' }
        if ($Mode -eq 'Peers') {
            $Configure += @('-DIXRAY_TESTS=ON', '-DIXRAY_MULTIPLAYER_VERIFY_TEST_FAILURE=ON')
        }
        $null = Invoke-CheckpointStep 'configure' $CMake $Configure $Source $EngineBuild.configureTimeoutSeconds
        $Targets = @($EngineBuild.targets)
        if ($RenderedStalkerCase) { $Targets = @($Targets + @('CoopCoordinator', 'xrEngine', 'xrRender_R2') | Select-Object -Unique) }
        $BuildArguments = @('--build', $Build, '--config', $EngineConfiguration, '--parallel', '--target') + $Targets
        $null = Invoke-CheckpointStep 'build' $CMake $BuildArguments $Source $EngineBuild.buildTimeoutSeconds
        if ($Mode -eq 'BaselineRuntime') {
            $BinaryDirectory = Join-Path $Build "bin/$EngineConfiguration"
            if ($LanCase) {
                $Report.status = Invoke-CoopLanRuntime $RuntimeRoot $Map $Config $RuntimeCase $BinaryDirectory $LanHostAddress $LanGuestAddress $LanPort
            }
            elseif ($RenderedStalkerCase) {
                $Report.status = Invoke-CoopRenderedStalkerCheckpoint $RuntimeRoot $Map $BinaryDirectory $Config.coopRenderedStalkers
            }
            else {
                $Report.status = Invoke-W0Runtime $RuntimeRoot $Map $Config $RuntimeCase $BinaryDirectory $NavigationFault
            }
        }
        elseif ($Mode -eq 'BaselineBuild') {
            $Report.status = 'build_passed'
        }
    }
    elseif ($NativeTwoMap) {
        if (!$IsWindows -or ![Environment]::UserInteractive) { throw 'The native two-map checkpoint requires the Windows desktop.' }
        $RuntimeScripts = Join-Path $Source 'scripts/multiplayer/windows'
        . (Join-Path $RuntimeScripts 'W0Runtime.ps1')
        . (Join-Path $RuntimeScripts 'CoopTwoMap.ps1')
        $NativeOptions = if ($NativeSnapshots -or $NativeGameplay -or $NativeRestart -or $CoordinatorProbe -or $NativeRenderedLan -or $NativeRenderedTravel) { @{ Snapshots = $true } } else { @{} }
        $Runtime = Initialize-CoopNativeTwoMapRuntime $GameDataRoot $NativeMaps $Workspace $Definition.BaselineRuntime @NativeOptions -Portals:([bool] $NativeRenderedTravel)
        $Configure = @('-S', $Source, '-B', $Build, '-A', 'x64', '-DIXRAY_MP=ON', '-DIXRAY_MP_SQL=OFF')
        $Targets = @('xrServerCLI')
        if ($CoordinatorProbe) {
            $Configure += '-DIXRAY_TESTS=ON'
            $Targets += @('CoopCoordinator', 'TestCoopCoordinator')
        }
        if ($NativeRenderedLan -or $NativeRenderedTravel) {
            $Targets += @('CoopCoordinator', 'xrEngine', 'xrRender_R2')
        }
        $null = Invoke-CheckpointStep 'configure-native-coop' $CMake $Configure $Source $Config.configureTimeoutSeconds
        $BuildArguments = @('--build', $Build, '--config', $Config.configuration, '--parallel', '--target') + $Targets
        $null = Invoke-CheckpointStep 'build-native-coop' $CMake $BuildArguments $Source $Config.buildTimeoutSeconds
        $Engine = Join-Path $Build "bin/$($Config.configuration)/xrServerCLI.exe"
        if ($NativeRenderedLan) {
            . (Join-Path $RuntimeScripts 'CoopRenderedLan.ps1')
            $Report.status = Invoke-CoopRenderedLanCheckpoint $Runtime $NativeMaps[0] (Split-Path -Parent $Engine) $Definition.BaselineRuntime
        }
        elseif ($NativeRenderedTravel) {
            . (Join-Path $RuntimeScripts 'CoopRenderedLan.ps1')
            . (Join-Path $RuntimeScripts 'CoopRenderedTravel.ps1')
            $Report.status = Invoke-CoopRenderedTravelCheckpoint $Runtime $NativeMaps $NativePortalArrivals (Split-Path -Parent $Engine) `
                $Definition.BaselineRuntime -Scenario $NativeRenderedTravel
        }
        elseif ($CoordinatorProbe) {
            $Bin = Split-Path -Parent $Engine
            $Report.status = Invoke-CoopNativeListenerProbe (Join-Path $Bin 'TestCoopCoordinator.exe') (Join-Path $Bin 'CoopCoordinator.exe') `
                $Engine $Runtime $NativeMaps $Config.nativeWorkerTimeoutSeconds -Admission:$NativeAdmission -Replication:$NativeReplication
        }
        else {
            $Program = Build-CoopTwoMapProbe $Source $Workspace $CMake $Config
            if ($NativeRestart) {
                $Report.status = Invoke-CoopNativeRestartProbe $Program $Engine $Runtime $NativeMaps $Config.nativeWorkerTimeoutSeconds
            }
            elseif ($NativeGameplay) {
                $Report.status = Invoke-CoopNativeGameplayProbe $Program $Engine $Runtime $NativeMaps $Config.nativeWorkerTimeoutSeconds
            }
            else {
                $Report.status = Invoke-CoopNativeTwoMapProbe $Program $Engine $Runtime $NativeMaps $Config.nativeWorkerTimeoutSeconds @NativeOptions
            }
        }
    }
    elseif ($ImportMode) {
        if (!$IsWindows) { throw 'The Anomaly import checkpoints require Windows.' }
        $RuntimeScripts = Join-Path $Source 'scripts/multiplayer/windows'
        . (Join-Path $RuntimeScripts 'CoopImport.ps1')
        $Donor = (Get-Item -LiteralPath $AnomalyRoot).FullName
        $null = Get-CoopAnomalyArchives $Donor
        $Render = $Mode -eq 'CoopRenderImport'
        $CompressorOnly = if ($Render) { 'OFF' } else { 'ON' }
        $Configure = @('-S', $Source, '-B', $Build, '-A', 'x64', "-DIXRAY_COMPRESSOR_ONLY=$CompressorOnly", '-DIXRAY_USE_COMPRESSOR=ON', '-DIXRAY_MP=OFF')
        $null = Invoke-CheckpointStep 'configure' $CMake $Configure $Source $Config.configureTimeoutSeconds
        $BuildArguments = @('--build', $Build, '--config', $Config.configuration, '--parallel', '--target') + $Config.targets
        $null = Invoke-CheckpointStep 'build' $CMake $BuildArguments $Source $Config.buildTimeoutSeconds
        $BinaryDirectory = Join-Path $Build "bin/$($Config.configuration)"
        $Preflight = Invoke-CoopAnomalyImport $Donor $Definition.CoopImport $Workspace $BinaryDirectory -IncludeRenderTextures:$Render
        if ($Render) {
            . (Join-Path $RuntimeScripts 'W0Runtime.ps1')
            . (Join-Path $RuntimeScripts 'CoopRenderImport.ps1')
            $Runtime = Initialize-CoopPreviewRuntime $GameDataRoot $Report.import.payloadDirectory $Workspace $Config
            $Report.status = Invoke-CoopRenderedImport $Runtime $Config $BinaryDirectory $Definition.CoopImport.maps
        }
        elseif ($Mode -eq 'CoopTwoMap') {
            . (Join-Path $RuntimeScripts 'CoopTwoMap.ps1')
            $Program = Build-CoopTwoMapProbe $Source $Workspace $CMake $Config
            $Report.status = Invoke-CoopTwoMapProbe $Program $Workspace $Config.workerTimeoutSeconds
        }
        else {
            $Report.status = $Preflight
        }
    }
    else {
        $Configure = @('-S', $Config.sourceDirectory, '-B', $Build, '-DIXRAY_MULTIPLAYER_VERIFY_TEST_FAILURE=ON', "-DCMAKE_BUILD_TYPE=$($Config.configuration)")
        if ($Config.architecture) {
            $Configure += @('-A', $Config.architecture)
        }
        $null = Invoke-CheckpointStep 'configure' $CMake $Configure $Source $Config.configureTimeoutSeconds
        $null = Invoke-CheckpointStep 'build' $CMake @('--build', $Build, '--config', $Config.configuration, '--target', $Config.target) $Source $Config.buildTimeoutSeconds
    }

    if ($Mode -in @('Portable', 'Peers')) {
        $CTestArgs = @('--test-dir', $Build, '-C', $Config.configuration, '--no-tests=error', '--output-on-failure', '--verbose')
        $Unit = $Definition.Portable
        $Tests = @(@{ name = $Unit.test; successMessage = $Unit.testSuccessMessage; step = 'test' })
        if ($Unit.PSObject.Properties['additionalTests']) {
            $Tests += $Unit.additionalTests
        }
        foreach ($Test in $Tests) {
            Invoke-AssertedCTest $CTest $CTestArgs $Source $Unit.testTimeoutSeconds $Test
        }

        $FailurePattern = '^' + [regex]::Escape($Unit.deliberateFailureTest) + '$'
        $FailureResults = Join-Path $Bundle 'deliberate-failure.xml'
        $null = Invoke-CheckpointStep 'deliberate-failure' $CTest ($CTestArgs + @('-R', $FailurePattern, '--output-junit', $FailureResults)) $Source $Unit.testTimeoutSeconds @(8)
        $FailureResult = Read-CheckpointTest $FailureResults $Unit.deliberateFailureTest
        $Failure = $FailureResult.SelectSingleNode('failure')
        $FailureOutput = $FailureResult.SelectSingleNode('system-out')
        if ($FailureResult.GetAttribute('status') -cne 'fail' -or !$Failure -or $Failure.GetAttribute('message') -cne 'Failed' -or
            !$FailureOutput -or ($FailureOutput.InnerText -split '\r?\n') -cnotcontains $Unit.deliberateFailureMessage) {
            throw 'Expected assertion did not fail. See deliberate-failure.xml.'
        }
        if ($Mode -eq 'Peers') {
            $PeerTests = @($Config.test)
            if ($Config.PSObject.Properties['additionalTests']) {
                $PeerTests += $Config.additionalTests
            }
            foreach ($Test in $PeerTests) {
                Invoke-AssertedCTest $CTest $CTestArgs $Source $Config.testTimeoutSeconds $Test
            }
            $Report.status = 'peers_passed'
        }
        else {
            $Report.status = 'portable_passed'
        }
    }
}
catch {
    $Report.error = $_.Exception.Message
    [Console]::Error.WriteLine($Report.error)
}
finally {
    Write-W0CheckpointReport $Report $ReportPath
    Write-Host "W0 result $($Report.status)"
    Write-Host "W0 report $ReportPath"
}

if ($Report.status -in @('failed', 'runtime_observation_failed', 'runtime_observation_incomplete')) {
    exit 1
}

