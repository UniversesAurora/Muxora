[CmdletBinding()]
param(
    [string]$QtRoot,
    [string]$PackageDirectory,
    [switch]$ReleaseOnly
)
$ErrorActionPreference = 'Stop'
$taskRepository = Split-Path -Parent $PSScriptRoot
& (Join-Path $PSScriptRoot 'tests/deployment-test.ps1')
& (Join-Path $PSScriptRoot 'tests/toolchain-test.ps1')
$taskBuildArguments = @{}
if ($QtRoot) { $taskBuildArguments.QtRoot = $QtRoot }
$taskPackage = if ($PackageDirectory) {
    [IO.Path]::GetFullPath($PackageDirectory, $taskRepository)
} else {
    Join-Path $taskRepository 'out/package/muxora-preview'
}
$taskReleaseArguments = $taskBuildArguments.Clone()
if ($PackageDirectory) { $taskReleaseArguments.PackageDirectory = $taskPackage }
if (-not $ReleaseOnly) {
    & (Join-Path $PSScriptRoot 'build.ps1') -Configuration Debug -Test @taskBuildArguments
}
& (Join-Path $PSScriptRoot 'build.ps1') -Configuration Release -Test -Package @taskReleaseArguments
. (Join-Path $PSScriptRoot 'deployment.ps1')
. (Join-Path $PSScriptRoot 'toolchain.ps1')
$taskQt = Resolve-QtKit $QtRoot $taskRepository
$taskToolchain = Enter-Toolchain $taskQt
$taskCmake = $taskToolchain.Cmake
$taskCtest = $taskToolchain.Ctest
$taskNinja = $taskToolchain.Ninja
function Invoke-Verification([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "Verification failed ($LASTEXITCODE): $Program" }
}
# Programs that show windows run on a desktop of their own, see docs/testing.md.
$taskTestDesktop = Join-Path $taskRepository 'out/build/dev-release/modules/window-system/tests/window-system-test-desktop.exe'
try {
    $taskStandalone = Join-Path $taskRepository 'out/build/standalone'
    $taskInstall = Join-Path $taskRepository 'out/install/window-system'
    $taskExternal = Join-Path $taskRepository 'out/build/external-host'
    $taskExternalLua = Join-Path $taskRepository 'out/build/external-lua-host'
    foreach ($taskBuild in @($taskStandalone, $taskExternal, $taskExternalLua)) {
        if ($taskStale = Get-StaleBuildReason $taskToolchain $taskBuild) {
            Write-Host "Build directory is stale: $taskStale; clearing $taskBuild"
            Remove-OutputItem $taskBuild (Join-Path $taskRepository 'out')
        }
    }
    $taskCommon = @('-G', 'Ninja', "-DCMAKE_CXX_COMPILER=$($taskToolchain.Compiler)",
        "-DCMAKE_MAKE_PROGRAM=$taskNinja", '-DCMAKE_BUILD_TYPE=Release')
    Invoke-Verification $taskCmake (@('-S', (Join-Path $taskRepository 'modules/window-system'),
        '-B', $taskStandalone, "-DCMAKE_PREFIX_PATH=$taskQt", '-DWINDOW_SYSTEM_BUILD_TESTS=ON') + $taskCommon)
    Invoke-Verification $taskCmake @('--build', $taskStandalone, '--parallel', '4')
    Invoke-Verification $taskCtest @('--test-dir', $taskStandalone, '--output-on-failure', '--no-tests=error',
        '--parallel', '4', '-LE', '^input$',
        '--output-junit', (Join-Path $taskRepository 'out/test-results/standalone.xml'))
    Invoke-Verification $taskCmake @('--install', $taskStandalone, '--prefix', $taskInstall)
    Invoke-Verification $taskCmake (@('-S', (Join-Path $taskRepository 'modules/window-system/tests/fixtures/external-host'),
        '-B', $taskExternal, "-DCMAKE_PREFIX_PATH=$taskInstall;$taskQt") + $taskCommon)
    Invoke-Verification $taskCmake @('--build', $taskExternal, '--parallel', '4')
    Invoke-Verification $taskTestDesktop @($taskCtest, '--test-dir', $taskExternal, '--output-on-failure', '--no-tests=error',
        '--output-junit', (Join-Path $taskRepository 'out/test-results/external-host.xml'))
    # The Lua bridge against the installed WindowSystem, without the Muxora application.
    Invoke-Verification $taskCmake (@('-S', (Join-Path $taskRepository 'modules/window-system-lua/tests/fixtures/external-host'),
        '-B', $taskExternalLua, "-DCMAKE_PREFIX_PATH=$taskInstall;$taskQt") + $taskCommon)
    Invoke-Verification $taskCmake @('--build', $taskExternalLua, '--parallel', '4')
    Invoke-Verification $taskTestDesktop @($taskCtest, '--test-dir', $taskExternalLua, '--output-on-failure', '--no-tests=error',
        '--output-junit', (Join-Path $taskRepository 'out/test-results/external-lua-host.xml'))
    # The packaged application must start without SDK or compiler directories on
    # PATH; its deployment directory is the only source of Qt/runtime DLLs.
    $taskPwsh = Join-Path $PSHOME 'pwsh.exe'
    $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
    $taskSmokeState = Join-Path $taskRepository 'out/package smoke checks'
    Push-Location $taskPackage
    try {
        Invoke-Verification $taskTestDesktop @((Join-Path $taskPackage 'muxora.exe'),
            '--fresh', '--smoke', '--state-dir', $taskSmokeState)
    } finally { Pop-Location }
    $taskSmokeLayout = Join-Path $taskSmokeState 'window-layout.json'
    if (-not (Test-Path -LiteralPath $taskSmokeLayout)) { throw 'Packaged application did not save its smoke layout.' }
    $taskSmokeSnapshot = Get-Content -LiteralPath $taskSmokeLayout -Raw | ConvertFrom-Json
    if (-not $taskSmokeSnapshot.model) { throw 'Packaged application saved an invalid smoke layout.' }
    # Kept above for inspection when a check fails; a passed check leaves nothing.
    Remove-OutputItem $taskSmokeState (Join-Path $taskRepository 'out')
    @{ checkedAtUtc = [DateTime]::UtcNow.ToString('o'); exitCode = 0;
       sdkRemovedFromPath = $true; statePathWithSpaces = $true } |
        ConvertTo-Json | Set-Content -LiteralPath (Join-Path $taskRepository 'out/test-results/package-smoke.json') -Encoding utf8NoBOM
    foreach ($taskCheck in @('application-language-test', 'application-exit-test', 'application-view-test', 'lua-deployment-test')) {
        Invoke-Verification $taskTestDesktop @($taskPwsh, '-NoProfile', '-File',
            (Join-Path $PSScriptRoot "tests/$taskCheck.ps1"), '-PackageDirectory', $taskPackage)
    }
    $taskConfigurations = if ($ReleaseOnly) { 'release' } else { 'debug, release' }
    Write-Host "Verification passed: translations, $taskConfigurations, standalone, installed API and Lua host, deployed application, exit/restart, view-state restart and Lua deployment."
    Write-Host 'The input suites were not run: they move the real pointer, see docs/testing.md.'
} finally { Exit-Toolchain $taskToolchain }
