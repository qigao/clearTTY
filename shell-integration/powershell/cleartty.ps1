# Selected explicitly with pwsh -NoExit -File <absolute path>. This process owns
# the hooks; no user profile, execution policy or key handler is rewritten.
try {
    if ($PSVersionTable.PSVersion -lt [version]'7.2') {
        throw 'ClearTTY shell integration requires PowerShell7.2 or newer.'
    }
    & {
        if (-not $IsWindows -or $Host.Name -ne 'ConsoleHost' -or
            $ExecutionContext.SessionState.LanguageMode -ne 'FullLanguage' -or
            [Console]::IsInputRedirected -or [Console]::IsOutputRedirected) {
            throw 'ClearTTY integration requires an interactive Windows ConsoleHost in FullLanguage mode.'
        }
        if (Get-Variable -Name __ClearTTYShell -Scope Global -ErrorAction Ignore) {
            throw 'ClearTTY shell integration is already installed in this session.'
        }
        Import-Module PSReadLine -MinimumVersion 2.1 -NoClobber -ErrorAction Stop
        $originalPrompt = Get-Command prompt -CommandType Function -ErrorAction Stop
        $originalReader = Get-Command PSConsoleHostReadLine -CommandType Function -ErrorAction Stop
        $state = [pscustomobject]@{
            Prompt = $originalPrompt.ScriptBlock
            Reader = $originalReader.ScriptBlock
            OutputOpen = $false
            HistoryId = 0L
            Utf8 = [System.Text.UTF8Encoding]::new($false, $true)
        }
        $promptHook = {
            $successful = $?
            try {
                # Delegation must observe the saved failure bit. Ignore sets $?
                # without writing an error stream or adding an $Error record.
                if (-not $successful) { Write-Error 'ClearTTY saved execution status.' -ErrorAction Ignore }
                $text = $global:__ClearTTYShell.Prompt.InvokeReturnAsIs()
                if ($text -isnot [string] -or $text.Length -eq 0) {
                    throw 'The selected prompt must return a nonempty string.'
                }
                $entry = Get-History -Count 1 -ErrorAction Stop
                $historyId = if ($null -eq $entry) { 0L } else { $entry.Id }
                $end = ''
                if ($global:__ClearTTYShell.OutputOpen) {
                    $end = if ($historyId -gt $global:__ClearTTYShell.HistoryId) {
                        "`e]133;D;$([int](-not $successful))`a"
                    } else { "`e]133;D`a" }
                }
                $uri = ''
                if ($pwd.Provider.Name -eq 'FileSystem') {
                    # Validate the original UTF-16 before Uri can normalize it.
                    $null = $global:__ClearTTYShell.Utf8.GetByteCount($pwd.ProviderPath)
                    foreach ($character in $pwd.ProviderPath.ToCharArray()) {
                        if ([char]::IsControl($character)) { throw 'Current directory contains an OSC7 control character.' }
                    }
                    $path = $pwd.ProviderPath.Replace('\','/')
                    $prefix = 'file://'
                    if ($path.StartsWith('//')) {
                        $separator = $path.IndexOf('/',2)
                        if ($separator -le 2 -or $path.StartsWith('//?/') -or $path.StartsWith('//./')) {
                            throw 'Current directory is not a supported native file URI path.'
                        }
                        $authority = $path.Substring(2,$separator-2)
                        $hostUri = [System.Uri]::new("file://$authority/")
                        if ($hostUri.UserInfo.Length -ne 0 -or $hostUri.Port -ne -1 -or
                            $hostUri.Query.Length -ne 0 -or $hostUri.Fragment.Length -ne 0 -or
                            $global:__ClearTTYShell.Utf8.GetByteCount($hostUri.Host) -gt 255) {
                            throw 'Current directory has an unsupported OSC7 authority.'
                        }
                        $prefix = $hostUri.GetLeftPart([System.UriPartial]::Authority)
                        $path = $path.Substring($separator)
                    } elseif ($path -cmatch '^[A-Za-z]:/') {
                        $path = '/' + $path
                    } else { throw 'Current directory is not a supported native file URI path.' }
                    # Count the URI's leading slash too, matching the VT codec.
                    if ($global:__ClearTTYShell.Utf8.GetByteCount($path) -gt 4096) {
                        throw 'Current directory exceeds the OSC7 decoded UTF-8 path limit.'
                    }
                    # Encode literal data exactly once, then retain only native
                    # path delimiters. "%2F" in a name is encoded as "%252F".
                    $uri = $prefix + [System.Uri]::EscapeDataString($path).Replace('%2F','/').Replace('%3A',':')
                }
                $global:__ClearTTYShell.HistoryId = $historyId
                $global:__ClearTTYShell.OutputOpen = $false
                return "$end`e]7;$uri`a`e]133;A`a$text`e]133;B`a"
            } catch {
                [Console]::Error.WriteLine("ClearTTY shell integration: $($_.Exception.Message)")
                [Environment]::Exit(1)
            }
        }
        $readerHook = {
            $successful = $?
            try {
                if (-not $successful) { Write-Error 'ClearTTY saved execution status.' -ErrorAction Ignore }
                $line = $global:__ClearTTYShell.Reader.InvokeReturnAsIs()
                if ($line -isnot [string]) {
                    throw 'The selected console reader must return a string.'
                }
                if (-not [string]::IsNullOrWhiteSpace($line)) {
                    [Console]::Write("`e]133;C`a")
                    $global:__ClearTTYShell.OutputOpen = $true
                }
                return $line
            } catch {
                [Console]::Error.WriteLine("ClearTTY shell integration: $($_.Exception.Message)")
                [Environment]::Exit(1)
            }
        }
        # All required resources are admitted before publishing either hook.
        Set-Variable -Name __ClearTTYShell -Scope Global -Value $state -ErrorAction Stop
        Set-Item Function:global:prompt -Value $promptHook -ErrorAction Stop
        Set-Item Function:global:PSConsoleHostReadLine -Value $readerHook -ErrorAction Stop
    }
} catch {
    [Console]::Error.WriteLine("ClearTTY shell integration: $($_.Exception.Message)")
    [Environment]::Exit(1)
}
