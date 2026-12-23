[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')][string]$Configuration = 'Debug',
    [string]$QtRoot,
    [switch]$Test,
    # CTest label regex for -Test: model, widget, desktop, render, input or a combination such as 'model|widget'.
    [string]$TestLabel,
    # CTest name regex for -Test, for example 'tab-layout|pinned-layout'.
    [string]$TestName,
    [switch]$Run,
    # Passed to Muxora by -Run.
    [string[]]$RunArguments,
    [switch]$Package,
    [string]$PackageDirectory
)
$ErrorActionPreference = 'Stop'
$taskRepository = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'deployment.ps1')
. (Join-Path $PSScriptRoot 'toolchain.ps1')
$taskLocalFile = Join-Path $taskRepository '.local/sdk.json'
$QtRoot = Resolve-QtKit $QtRoot $taskRepository
$taskQtInstallation = Split-Path -Parent (Split-Path -Parent $QtRoot)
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
        Invoke-Checked $taskCmake @('--build', $taskBuild, '--parallel', '4')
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
            $taskPackageDirectory = if ($PackageDirectory) {
                [IO.Path]::GetFullPath($PackageDirectory, $taskRepository)
            } else {
                Join-Path $taskRepository 'out/package/muxora-preview'
            }
            Reset-ManagedDeployment $taskPackageDirectory (Join-Path $taskRepository 'out')
            Copy-Item -LiteralPath $taskExecutable -Destination $taskPackageDirectory -Force
            $taskPackagedExe = Join-Path $taskPackageDirectory 'muxora.exe'
            foreach ($taskLibrary in $taskLibraries) {
                Copy-Item -LiteralPath (Join-Path $taskBuild "bin/$taskLibrary") -Destination $taskPackageDirectory -Force
            }
            Invoke-Checked (Join-Path $QtRoot 'bin/windeployqt.exe') @(
                '--dir', $taskPackageDirectory, '--no-translations',
                # The Visual C++ runtime is copied below from Visual Studio's redist directory.
                '--no-compiler-runtime',
                # DirectX Shader Compiler serves Qt's D3D12 rendering, which the
                # preview does not use yet (GPU terminal rendering arrives in 7.2).
                '--no-system-dxc-compiler',
                '--skip-plugin-types', 'imageformats,iconengines,networkinformation,tls,qmltooling',
                # QML imports of the Quick windows (QtQuick, QtQuick.Shapes).
                '--qmldir', (Join-Path $taskRepository 'src/workspace_host/qml'),
                '--qmldir', (Join-Path $taskRepository 'modules/window-system/src/quick'),
                ('--' + $Configuration.ToLowerInvariant()), $taskPackagedExe)
            Copy-Item -LiteralPath (Join-Path $taskRepository 'LICENSE') -Destination $taskPackageDirectory -Force
            if (Test-Path -LiteralPath (Join-Path $taskRepository 'THIRD_PARTY_NOTICES.md')) {
                Copy-Item -LiteralPath (Join-Path $taskRepository 'THIRD_PARTY_NOTICES.md') -Destination $taskPackageDirectory -Force
            }
            $taskLicenses = Join-Path $taskQtInstallation 'Licenses'
            if (Test-Path -LiteralPath $taskLicenses) {
                Copy-Item -LiteralPath $taskLicenses -Destination (Join-Path $taskPackageDirectory 'licenses') -Recurse -Force
            }
            Copy-Item -LiteralPath (Join-Path $taskRepository 'third_party/licenses') -Destination (Join-Path $taskPackageDirectory 'licenses/open-source') -Recurse -Force
            $taskQtVersion = (& (Join-Path $QtRoot 'bin/qmake.exe') -query QT_VERSION | Out-String).Trim()
            if ($LASTEXITCODE -ne 0 -or $taskQtVersion -notmatch '^\d+\.\d+\.\d+$') {
                throw 'Unable to read the Qt version for the deployment inventory.'
            }
            $taskSbom = Join-Path $QtRoot "sbom/qtbase-$taskQtVersion.spdx.json"
            if (Test-Path -LiteralPath $taskSbom) {
                Copy-Item -LiteralPath $taskSbom -Destination (Join-Path $taskPackageDirectory 'licenses/qtbase-sbom.spdx.json') -Force
            }
            # App-local Visual C++ runtime: the preview runs without installing vc_redist.
            Copy-MsvcRuntime $taskToolchain $taskPackageDirectory
            $taskBuildInfo = @{ qt = $taskQtVersion; configuration = $Configuration;
                application = '0.1.0-window-preview'; compiler = $taskToolchain.Description }
            $taskBuildInfo |
                ConvertTo-Json | Set-Content -LiteralPath (Join-Path $taskPackageDirectory 'build-info.json') -Encoding utf8NoBOM
            $taskExecutable = $taskPackagedExe
            Write-DeploymentInventory $taskPackageDirectory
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
