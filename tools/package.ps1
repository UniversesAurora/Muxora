# Packs the program for another Windows computer. There it is unpacked anywhere
# and started; settings go where the system has them.
[CmdletBinding()]
param(
    # Of the archive and of the directory in it. Muxora when left out: always the
    # same, so that each one unpacks over the last.
    [ValidatePattern('^[^\\/:*?"<>|]+$')][string]$Name,
    # Where the archive goes, over one of the same name. out/dist when left out.
    [string]$OutputDirectory,
    [string]$QtRoot
)
$ErrorActionPreference = 'Stop'
$taskRepository = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'deployment.ps1')
. (Join-Path $PSScriptRoot 'toolchain.ps1')
$taskBuildArguments = @{ Configuration = 'Release' }
if ($QtRoot) { $taskBuildArguments.QtRoot = $QtRoot }
& (Join-Path $PSScriptRoot 'build.ps1') @taskBuildArguments

$taskOutput = Join-Path $taskRepository 'out'
$taskBuild = Join-Path $taskOutput 'build/dev-release'
$taskDist = if ($OutputDirectory) { $PSCmdlet.GetUnresolvedProviderPathFromPSPath($OutputDirectory) } else { Join-Path $taskOutput 'dist' }
# With a space and characters outside ASCII, as people's directories have.
$taskWork = Join-Path $taskOutput 'package check 检查'
function Invoke-Checked([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program failed with exit code $LASTEXITCODE" }
}
$taskToolchain = Enter-Toolchain (Resolve-QtKit $QtRoot $taskRepository)
try {
    Remove-OutputItem $taskWork $taskOutput
    $taskPack = @('--config', (Join-Path $taskBuild 'CPackConfig.cmake'), '-B', $taskWork)
    if ($Name) { $taskPack += '-D', "CPACK_PACKAGE_FILE_NAME=$Name" }
    Invoke-Checked (Join-Path (Split-Path $taskToolchain.Cmake) 'cpack.exe') $taskPack
    $taskArchive = Get-Item -Path (Join-Path $taskWork '*.7z')

    # The archive itself has to start, with nothing of this computer's SDK in reach.
    Push-Location -LiteralPath $taskWork
    try { Invoke-Checked $taskToolchain.Cmake @('-E', 'tar', 'xf', $taskArchive.FullName) } finally { Pop-Location }
    $taskProgram = Join-Path $taskWork "$($taskArchive.BaseName)/muxora.exe"
    $taskState = Join-Path $taskWork 'state'
    Get-ChildItem Env: | Where-Object Name -Match '^(QT|QML|QSG)' | Remove-Item
    $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
    Invoke-Checked (Join-Path $taskBuild 'modules/window-system/tests/window-system-test-desktop.exe') @(
        $taskProgram, '--smoke', '--state-dir', $taskState)
    if (-not (Test-Path -LiteralPath (Join-Path $taskState 'window-layout.json'))) { throw 'The packed program did not save its layout.' }

    New-Item -ItemType Directory -Path $taskDist -Force | Out-Null
    Move-Item -LiteralPath $taskArchive.FullName -Destination $taskDist -Force
    Write-Host "Ready: $(Join-Path $taskDist $taskArchive.Name)"
} finally {
    Exit-Toolchain $taskToolchain
    Remove-OutputItem $taskWork $taskOutput
}
