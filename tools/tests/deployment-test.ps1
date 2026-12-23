[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$taskRepository = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
. (Join-Path $taskRepository 'tools/deployment.ps1')
$taskOutput = Join-Path $taskRepository 'out'
$taskFixture = Join-Path $taskOutput 'test-deployment-fixture'
$taskAssertions = 0
function Assert-Deployment([bool]$Condition, [string]$Message) {
    if (!$Condition) { throw $Message }
    $script:taskAssertions++
}
try {
    Remove-OutputItem $taskFixture $taskOutput
    $taskSource = Join-Path $taskFixture 'source'
    $taskTarget = Join-Path $taskFixture 'program'
    function Set-Source([string[]]$Files) {
        Remove-OutputItem $taskSource $taskOutput
        foreach ($taskRelative in $Files) {
            $taskFile = Join-Path $taskSource $taskRelative
            New-Item -ItemType Directory -Path (Split-Path $taskFile) -Force | Out-Null
            [IO.File]::WriteAllText($taskFile, $Files -join ' ')
        }
    }
    Set-Source 'muxora.exe', 'old.dll', 'plugins/old/a.dll'
    Update-Deployment $taskSource $taskTarget $taskOutput
    foreach ($taskRelative in 'data/window-layout.json', 'mine.txt', 'plugins/mine.dll') {
        New-Item -ItemType Directory -Path (Split-Path (Join-Path $taskTarget $taskRelative)) -Force | Out-Null
        [IO.File]::WriteAllText((Join-Path $taskTarget $taskRelative), 'of the user')
    }
    Set-Source 'muxora.exe', 'new.dll'
    Update-Deployment $taskSource $taskTarget $taskOutput
    $taskFound = @(Get-ChildItem -LiteralPath $taskTarget -Recurse -Force | ForEach-Object { [IO.Path]::GetRelativePath($taskTarget, $_.FullName).Replace('\', '/') } | Sort-Object)
    Assert-Deployment (($taskFound -join ' ') -eq 'data data/window-layout.json mine.txt muxora.exe new.dll plugins plugins/mine.dll') "Wrong files after the replacement: $taskFound"
    Assert-Deployment ((Get-Content -LiteralPath (Join-Path $taskTarget 'muxora.exe') -Raw) -eq 'muxora.exe new.dll') 'The program was not replaced.'
    Assert-Deployment ((Get-Content -LiteralPath (Join-Path $taskTarget 'mine.txt') -Raw) -eq 'of the user') 'A file of the user was changed.'
    $taskRejected = $false
    try { Assert-OutputPath (Join-Path $taskRepository 'src') $taskOutput | Out-Null } catch { $taskRejected = $true }
    Assert-Deployment $taskRejected 'Out-of-output path was allowed.'
    $taskRejected = $false
    try { Assert-OutputPath $taskOutput $taskOutput | Out-Null } catch { $taskRejected = $true }
    Assert-Deployment $taskRejected 'Output root itself was allowed for removal.'
    Write-Host "Deployment checks passed: $taskAssertions assertions."
} finally { Remove-OutputItem $taskFixture $taskOutput }
