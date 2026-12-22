[CmdletBinding()]
param(
    # Measures how many of the display's refreshes a complete workspace has new content for.
    [Parameter(Mandatory, ParameterSetName = 'Frames')][switch]$Frames,
    # Measures how long a terminal takes to draw a frame and to take a flood of output.
    [Parameter(Mandatory, ParameterSetName = 'Terminal')][switch]$Terminal,
    [Parameter(Mandatory, ParameterSetName = 'Layout')][ValidatePattern('^[A-Za-z0-9._-]+$')][string]$Name,
    [string]$Tabs = '100,500,1000',
    [ValidateRange(1, 100000)][int]$Repeat = 30,
    [ValidateSet('all', 'restore', 'create', 'close', 'move', 'split', 'ratio', 'keys', 'save', 'cycle', 'group', 'batch-close')]
    [string[]]$Scenario = @(),
    [switch]$Visible,
    [string]$QtRoot
)
# Builds the opt-in benchmarks in their own Release directory. -Name
# measures layout operations and writes out/test-results/bench-<Name>.json; -Frames
# writes out/test-results/frames-<scene>.json; -Terminal writes
# out/test-results/bench-terminal.json. They give no verdict. The default dev builds and the fixed deployment directory are
# never touched.
$ErrorActionPreference = 'Stop'
$taskRepository = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'deployment.ps1')
. (Join-Path $PSScriptRoot 'toolchain.ps1')
$taskQt = Resolve-QtKit $QtRoot $taskRepository
$taskBuild = Join-Path $taskRepository 'out/build/bench-release'
$taskResults = Join-Path $taskRepository 'out/test-results'
$taskOutput = Join-Path $taskResults "bench-$Name.json"
function Invoke-Checked([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program failed with exit code $LASTEXITCODE" }
}
$taskOriginalPlatform = $env:QT_QPA_PLATFORM
$taskToolchain = Enter-Toolchain $taskQt
$taskCmake = $taskToolchain.Cmake
$taskNinja = $taskToolchain.Ninja
try {
    if ($taskStale = Get-StaleBuildReason $taskToolchain $taskBuild) {
        Write-Host "Build directory is stale: $taskStale; clearing $taskBuild"
        Remove-OutputItem $taskBuild (Join-Path $taskRepository 'out')
    }
    Invoke-Checked $taskCmake @('-S', $taskRepository, '-B', $taskBuild, '-G', 'Ninja',
        '-DCMAKE_BUILD_TYPE=Release', "-DCMAKE_PREFIX_PATH=$taskQt;$(Install-Packages $taskToolchain $taskRepository)",
        "-DCMAKE_CXX_COMPILER=$($taskToolchain.Compiler)", "-DCMAKE_MAKE_PROGRAM=$taskNinja",
        '-DBUILD_TESTING=OFF', '-DWINDOW_SYSTEM_BUILD_BENCHMARKS=ON', '-DTERMINAL_VIEW_BUILD_BENCHMARKS=ON')
    if ($Terminal) {
        Invoke-Checked $taskCmake @('--build', $taskBuild, '--parallel', '4', '--target', 'terminal-view-benchmark')
        $env:QT_QPA_PLATFORM = 'windows'
        New-Item -ItemType Directory -Path $taskResults -Force | Out-Null
        $taskReport = & (Join-Path $taskBuild 'modules/terminal-view/benchmarks/terminal-view-benchmark.exe') |
            Tee-Object -FilePath (Join-Path $taskResults 'bench-terminal.json')
        if ($LASTEXITCODE -ne 0) { throw "The benchmark ended with $LASTEXITCODE." }
        $taskReport
        return
    }
    Invoke-Checked $taskCmake @('--build', $taskBuild, '--parallel', '4', '--target',
        'window-system-layout-benchmark', 'window-system-quick-workspace-benchmark', 'window-system-test-desktop')
    $taskBenchmark = Join-Path $taskBuild 'modules/window-system/benchmarks/window-system-layout-benchmark.exe'
    if (-not (Test-Path -LiteralPath $taskBenchmark)) { throw "Benchmark executable missing: $taskBenchmark" }
    $taskCommit = (& git -C $taskRepository rev-parse --short HEAD | Out-String).Trim()
    if ($LASTEXITCODE -ne 0 -or -not $taskCommit) { throw 'Unable to read the current commit.' }
    if (& git -C $taskRepository status --porcelain --untracked-files=no) { $taskCommit += '-dirty' }
    New-Item -ItemType Directory -Path $taskResults -Force | Out-Null
    if ($Frames) {
        Remove-Item Env:QT_QPA_PLATFORM -ErrorAction SilentlyContinue
        $taskDesktop = (Get-ChildItem -LiteralPath $taskBuild -Recurse -Filter 'window-system-test-desktop.exe' | Select-Object -First 1).FullName
        $taskWorkspace = Join-Path $taskBuild 'modules/window-system/benchmarks/window-system-quick-workspace-benchmark.exe'
        foreach ($taskScene in 'far', 'near', 'rows', 'divider', 'drag', 'resize', 'two') {
            $taskReport = Join-Path $taskResults "frames-$taskScene.json"
            # One at a time: they would take the time to draw from each other.
            & $taskDesktop $taskWorkspace --commit $taskCommit --scene $taskScene --frames 600 --out $taskReport
            if ($LASTEXITCODE -eq 4) { throw 'The display is off: Windows gives no refresh signal and slows programs down. Not measured.' }
            if ($LASTEXITCODE -ne 0) { throw "Scene '$taskScene' did not finish." }
            $taskMeasured = Get-Content -LiteralPath $taskReport -Raw | ConvertFrom-Json
            $taskInterval = $taskMeasured.submissionInterval
            $taskMissed = $taskMeasured.missedRefreshes + [int]$taskMeasured.otherMissedRefreshes
            Write-Host ('{0,-8} {1:N1} of {2:N1} frames per second, {3} refreshes missed, p95 {4:N2} ms, longest {5:N2} ms' -f $taskScene,
                (1000 * $taskMeasured.shownFrames / $taskInterval.totalMs), $taskMeasured.refreshHz, $taskMissed, $taskInterval.p95Ms, $taskInterval.maxMs)
        }
        return
    }
    if ($Visible) { Remove-Item Env:QT_QPA_PLATFORM -ErrorAction SilentlyContinue }
    else { $env:QT_QPA_PLATFORM = 'offscreen' }
    $taskBenchmarkArguments = @('--tabs', $Tabs, '--repeat', "$Repeat")
    foreach ($taskScenario in $Scenario) {
        $taskBenchmarkArguments += @('--scenario', $taskScenario)
    }
    $taskBenchmarkArguments += @('--commit', $taskCommit, '--out', $taskOutput)
    Invoke-Checked $taskBenchmark $taskBenchmarkArguments
    Write-Host "Benchmark results: $taskOutput"
} finally {
    Exit-Toolchain $taskToolchain
    if ($null -eq $taskOriginalPlatform) { Remove-Item Env:QT_QPA_PLATFORM -ErrorAction SilentlyContinue }
    else { $env:QT_QPA_PLATFORM = $taskOriginalPlatform }
}
