[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')][string]$Configuration = 'Debug',
    [string]$QtRoot,
    # Only this target, for example muxora_lupdate. Not with cmake directly:
    # outside the environment prepared here it may record the compiler's
    # messages in another code page, and then everything is built anew.
    [string]$Target,
    [switch]$Test,
    # CTest label regex for -Test: model, widget, desktop, render, input or a combination such as 'model|widget'.
    [string]$TestLabel,
    # CTest name regex for -Test, for example 'tab-layout|pinned-layout'.
    [string]$TestName,
    [switch]$Run,
    # Passed to Muxora by -Run.
    [string[]]$RunArguments,
    # Replaces the program in out/package/muxora-preview.
    [switch]$Package
)
$ErrorActionPreference = 'Stop'
$taskRepository = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'deployment.ps1')
. (Join-Path $PSScriptRoot 'toolchain.ps1')
$taskLocalFile = Join-Path $taskRepository '.local/sdk.json'
$QtRoot = Resolve-QtKit $QtRoot $taskRepository
$taskToolchain = Enter-Toolchain $QtRoot
$taskCompiler = $taskToolchain.Compiler
$taskCmake = $taskToolchain.Cmake
$taskNinja = $taskToolchain.Ninja
$taskCtest = $taskToolchain.Ctest
function Invoke-Checked([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program failed with exit code $LASTEXITCODE" }
}
try {
    New-Item -ItemType Directory -Path (Split-Path -Parent $taskLocalFile) -Force | Out-Null
    $taskPrefixPath = "$QtRoot;$(Install-Packages $taskToolchain $taskRepository)"
    @{ qtRoot = $QtRoot; compiler = $taskCompiler; toolchain = $taskToolchain.Kind } | ConvertTo-Json |
        Set-Content -LiteralPath $taskLocalFile -Encoding utf8NoBOM
    $taskUserPresets = @{
        version = 6
        configurePresets = @(
            @{ name = 'dev-debug'; inherits = 'debug'; cacheVariables = @{
                CMAKE_PREFIX_PATH = $taskPrefixPath; CMAKE_CXX_COMPILER = $taskCompiler; CMAKE_MAKE_PROGRAM = $taskNinja } },
            @{ name = 'dev-release'; inherits = 'release'; cacheVariables = @{
                CMAKE_PREFIX_PATH = $taskPrefixPath; CMAKE_CXX_COMPILER = $taskCompiler; CMAKE_MAKE_PROGRAM = $taskNinja } }
        )
    }
    $taskUserPresets | ConvertTo-Json -Depth 8 |
        Set-Content -LiteralPath (Join-Path $taskRepository 'CMakeUserPresets.json') -Encoding utf8NoBOM
    $taskPreset = 'dev-' + $Configuration.ToLowerInvariant()
    $taskBuild = Join-Path $taskRepository "out/build/$taskPreset"
    if ($taskStale = Get-StaleBuildReason $taskToolchain $taskBuild) {
        Write-Host "Build directory is stale: $taskStale; clearing $taskBuild"
        Remove-OutputItem $taskBuild (Join-Path $taskRepository 'out')
    }
    # Everything started below gives way to the programs the user works with.
    $taskSelf = Get-Process -Id $PID
    $taskPriority = $taskSelf.PriorityClass
    $taskSelf.PriorityClass = 'BelowNormal'
    Push-Location $taskRepository
    try {
        Invoke-Checked $taskCmake @('--preset', $taskPreset)
        $taskBuildArguments = @('--build', $taskBuild, '--parallel', '4')
        if ($Target) { $taskBuildArguments += @('--target', $Target) }
        Invoke-Checked $taskCmake $taskBuildArguments
        if ($Test) {
            $taskTestOutput = Join-Path $taskRepository 'out/test-results'
            New-Item -ItemType Directory -Path $taskTestOutput -Force | Out-Null
            # Creating windows is serialized by Windows for the whole session:
            # beyond six at a time the suites mostly wait for each other, and
            # so do the user's own programs.
            $taskJobs = [Math]::Clamp([int][Math]::Floor([Environment]::ProcessorCount / 4), 1, 6)
            $taskCtestArguments = @('--test-dir', $taskBuild, '--output-on-failure', '--no-tests=error', '--parallel', $taskJobs,
                # Only for a suite that hangs outside its cases.
                '--timeout', '600')
            # Qt stops a suite once a single case or data row takes this long,
            # and names it. Every passed case starts the time again, so slow
            # is not mistaken for stuck; the longest takes a few seconds.
            $env:QTEST_FUNCTION_TIMEOUT = 60000
            if ($TestLabel) { $taskCtestArguments += @('-L', $TestLabel) }
            # These show windows on the user's desktop and move the real pointer.
            if ($TestLabel -notmatch 'input') {
                $taskCtestArguments += @('-LE', '^input$')
                Write-Host 'Not running the input suites: they move the real pointer, run them while the user is away (-TestLabel input).'
            }
            if ($TestName) { $taskCtestArguments += @('-R', $TestName) }
            $taskCtestArguments += @('--output-junit', (Join-Path $taskTestOutput "$taskPreset.xml"))
            Invoke-Checked $taskCtest $taskCtestArguments
        }
        $taskExecutable = Join-Path $taskBuild 'bin/muxora.exe'
        if ($Package) {
            $taskOutput = Join-Path $taskRepository 'out'
            $taskPackageDirectory = Join-Path $taskOutput 'package/muxora-preview'
            # Before the work, not after it.
            Assert-DeploymentStopped $taskPackageDirectory
            $taskStage = Join-Path $taskBuild 'install'
            Remove-OutputItem $taskStage $taskOutput
            Invoke-Checked $taskCmake @('--install', $taskBuild, '--component', 'Muxora', '--prefix', $taskStage)
            Update-Deployment $taskStage $taskPackageDirectory $taskOutput
            Remove-OutputItem $taskStage $taskOutput
            $taskExecutable = Join-Path $taskPackageDirectory 'muxora.exe'
        }
        if ($Run) {
            $taskSelf.PriorityClass = $taskPriority
            $taskStart = @{ FilePath = $taskExecutable; WorkingDirectory = (Split-Path -Parent $taskExecutable) }
            if ($RunArguments) { $taskStart.ArgumentList = $RunArguments }
            Start-Process @taskStart
        }
        Write-Host "Ready: $taskExecutable"
    } finally { Pop-Location }
} finally { Exit-Toolchain $taskToolchain }
