if ($env:TERM_PROGRAM -eq 'Muxora' -and -not $global:MuxoraPrompt) {
    $global:MuxoraPrompt = $function:prompt
    # The prompt that was there still sees whether the last command failed.
    # Windows PowerShell has no `e.
    function global:prompt {
        $ok = $?
        $code = if ($ok) { 0 } elseif ($global:LASTEXITCODE) { $global:LASTEXITCODE } else { 1 }
        $e = [char]27
        $report = "$e]133;D;$code$e\"
        if ($PWD.Provider.Name -eq 'FileSystem') { $report += "$e]9;9;$($PWD.ProviderPath)$e\" }
        if (-not $ok) { Write-Error 'x' -ErrorAction Ignore }
        "$report$e]133;A$e\$(& $global:MuxoraPrompt)$e]133;B$e\"
    }
    if (Get-Command PSConsoleHostReadLine -ErrorAction Ignore) {
        $global:MuxoraReadLine = $function:PSConsoleHostReadLine
        function global:PSConsoleHostReadLine {
            & $global:MuxoraReadLine
            [Console]::Write("$([char]27)]133;C$([char]27)\")
        }
    }
}
