# Without double quotes, since it is part of a command line.
$global:MuxoraPrompt = $function:prompt
# The prompt that was there still sees whether the last command failed.
# Windows PowerShell has no `e. A prompt sees the variables of what calls it,
# so ours are private.
function global:prompt {
    $private:ok = $?
    $private:code = if ($ok) { 0 } elseif ($global:LASTEXITCODE) { $global:LASTEXITCODE } else { 1 }
    $private:start = [char]27 + ']'
    $private:end = [char]27 + '\'
    $private:report = $start + '133;D;' + $code + $end
    if ($PWD.Provider.Name -eq 'FileSystem') { $report += $start + '9;9;' + $PWD.ProviderPath + $end }
    if (-not $ok) { Write-Error 'x' -ErrorAction Ignore }
    # Images can have moved the cursor by more rows than the console knows. What it
    # does not understand, an empty APC, makes it ask the terminal when PSReadLine
    # wants to know the row.
    $report + [char]27 + '_' + $end + $start + '133;A' + $end + (& $global:MuxoraPrompt) + $start + '133;B' + $end
}
if (Get-Command PSConsoleHostReadLine -ErrorAction Ignore) {
    $global:MuxoraReadLine = $function:PSConsoleHostReadLine
    function global:PSConsoleHostReadLine {
        $private:line = & $global:MuxoraReadLine
        if (-not [string]::IsNullOrWhiteSpace($line)) { [Console]::Write([char]27 + ']133;C' + [char]27 + '\') }
        $line
    }
}
