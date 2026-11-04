#Requires -Version 7.2
param(
    [Parameter(Mandatory)][string] $Integration,
    [Parameter(Mandatory)][string] $HistoryPath,
    [ValidateSet('Normal', 'Duplicate', 'BadPrompt', 'BadReader')][string] $Mode = 'Normal',
    [string] $Directory = ''
)
$ErrorActionPreference = 'Stop'
Import-Module PSReadLine -MinimumVersion 2.1 -ErrorAction Stop
Set-PSReadLineOption -HistorySaveStyle SaveNothing -HistorySavePath $HistoryPath -PredictionSource None
Set-PSReadLineOption -ContinuationPrompt 'ctty-more> '
$global:__ClearTTYTestAccepts = 0
Set-PSReadLineKeyHandler -Chord F12 -ScriptBlock {
    ++$global:__ClearTTYTestAccepts
    [Microsoft.PowerShell.PSConsoleReadLine]::AcceptLine()
}
$global:__ClearTTYTestDirectory = $Directory
$global:__ClearTTYTestOriginalReader = (Get-Command PSConsoleHostReadLine -CommandType Function).ScriptBlock
function global:PSConsoleHostReadLine {
    $global:__ClearTTYTestReaderStatus = $?
    $global:__ClearTTYTestOriginalReader.InvokeReturnAsIs()
}
$global:__ClearTTYTestPromptNumber = 0
function global:prompt {
    $global:__ClearTTYTestPromptStatus = $?
    $global:__ClearTTYTestErrorCount = $Error.Count
    ++$global:__ClearTTYTestPromptNumber
    "`e]2;pwsh-prompt-$global:__ClearTTYTestPromptNumber`aPS> "
}
if ($Mode -eq 'BadPrompt') { function global:prompt { throw 'authored prompt failure' } }
if ($Mode -eq 'BadReader') { function global:PSConsoleHostReadLine { throw 'authored reader failure' } }
. $Integration
if ($Mode -eq 'Duplicate') { . $Integration }
