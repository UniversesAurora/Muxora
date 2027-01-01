# Shared deployment operations. All recursive mutations stay within out/.

function Assert-OutputPath([string]$Path, [string]$OutputRoot) {
    $taskRoot = [IO.Path]::GetFullPath($OutputRoot).TrimEnd([IO.Path]::DirectorySeparatorChar)
    $taskTarget = [IO.Path]::GetFullPath($Path)
    if (-not $taskTarget.StartsWith($taskRoot + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
        throw "Output path must be inside $taskRoot : $taskTarget"
    }
    $taskAncestor = $taskTarget
    while ($taskAncestor -and $taskAncestor.Length -ge $taskRoot.Length) {
        if (Test-Path -LiteralPath $taskAncestor) {
            if ((Get-Item -LiteralPath $taskAncestor -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) {
                throw "Output path contains a link: $taskAncestor"
            }
        }
        $taskAncestor = [IO.Path]::GetDirectoryName($taskAncestor)
    }
    return $taskTarget
}
function Remove-OutputItem([string]$Path, [string]$OutputRoot) {
    $taskTarget = Assert-OutputPath $Path $OutputRoot
    if (-not (Test-Path -LiteralPath $taskTarget)) { return }
    $taskItem = Get-Item -LiteralPath $taskTarget -Force
    if ($taskItem.PSIsContainer) {
        $taskLinks = @(Get-ChildItem -LiteralPath $taskTarget -Recurse -Force |
            Where-Object { $_.Attributes -band [IO.FileAttributes]::ReparsePoint })
        if ($taskLinks.Count) { throw "Output directory contains a link: $($taskLinks[0].FullName)" }
        Remove-Item -LiteralPath $taskTarget -Recurse -Force
    } else { Remove-Item -LiteralPath $taskTarget -Force }
}
function Assert-DeploymentStopped([string]$Directory) {
    $taskExe = [IO.Path]::GetFullPath((Join-Path $Directory 'muxora.exe'))
    $taskRunning = @(Get-Process -Name muxora -ErrorAction SilentlyContinue |
        Where-Object { $_.Path -and [IO.Path]::GetFullPath($_.Path).Equals($taskExe, [StringComparison]::OrdinalIgnoreCase) })
    if ($taskRunning.Count) { throw "Deployment executable is running: $taskExe (PID $($taskRunning.Id -join ', ')). Close it before replacement." }
}
# Replaces the program in $Directory by the one in $Source. What the last
# replacement put there is listed beside the directory; anything else in it
# belongs to the user and stays.
function Update-Deployment([string]$Source, [string]$Directory, [string]$OutputRoot) {
    $taskDirectory = Assert-OutputPath $Directory $OutputRoot
    $taskList = "$taskDirectory.files.txt"
    Assert-DeploymentStopped $taskDirectory
    # The SSH agent has no window to close. Muxora starts it again.
    $taskAgent = Join-Path $taskDirectory 'muxora-agent.exe'
    $taskRunning = @(Get-Process -Name muxora-agent -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $taskAgent })
    if ($taskRunning.Count) {
        foreach ($taskProcess in $taskRunning) {
            # Each serves the keys of one data directory, which its arguments may name.
            $taskLine = (Get-CimInstance Win32_Process -Filter "ProcessId = $($taskProcess.Id)").CommandLine
            Start-Process -FilePath $taskAgent -ArgumentList (($taskLine -replace '^\s*("[^"]*"|\S+)\s*') + ' --quit') -Wait
        }
        $taskRunning | Wait-Process -Timeout 10
    }
    # AI programs keep theirs open and start it again when they need it.
    $taskBridge = Join-Path $taskDirectory 'muxora-mcp.exe'
    $taskRunning = @(Get-Process -Name muxora-mcp -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $taskBridge })
    if ($taskRunning.Count) { $taskRunning | Stop-Process -Force -PassThru | Wait-Process -Timeout 10 }
    if (Test-Path -LiteralPath $taskList) {
        $taskOld = @(Get-Content -LiteralPath $taskList)
        foreach ($taskRelative in $taskOld) { Remove-OutputItem (Join-Path $taskDirectory $taskRelative) $taskDirectory }
        # Deepest first, and only those that are empty now.
        $taskOld | ForEach-Object { for ($taskParent = Split-Path $_; $taskParent; $taskParent = Split-Path $taskParent) { $taskParent } } |
            Sort-Object -Unique -Descending | ForEach-Object { Join-Path $taskDirectory $_ } |
            Where-Object { (Test-Path -LiteralPath $_) -and -not (Get-ChildItem -LiteralPath $_ -Force | Select-Object -First 1) } |
            ForEach-Object { Remove-OutputItem $_ $taskDirectory }
    }
    New-Item -ItemType Directory -Path $taskDirectory -Force | Out-Null
    Get-ChildItem -LiteralPath $Source -File -Recurse -Force |
        ForEach-Object { [IO.Path]::GetRelativePath($Source, $_.FullName) } | Sort-Object |
        Set-Content -LiteralPath $taskList -Encoding utf8NoBOM
    Copy-Item -Path (Join-Path $Source '*') -Destination $taskDirectory -Recurse -Force
}
