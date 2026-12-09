# Register the Explorer context menu for the current user.
[CmdletBinding(DefaultParameterSetName = 'Register')]
param(
    [Parameter(ParameterSetName = 'Register')]
    [string] $Executable = (Join-Path $PSScriptRoot 'cleartty.exe'),

    [Parameter(ParameterSetName = 'Register')]
    [string] $Config,

    [Parameter(Mandatory, ParameterSetName = 'Remove')]
    [switch] $Remove
)

$ErrorActionPreference = 'Stop'

if (-not ('ClearTTY.ExplorerMenu' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;

namespace ClearTTY {
    public static class ExplorerMenu {
        [DllImport("shell32.dll")]
        private static extern void SHChangeNotify(int eventId, uint flags, IntPtr first, IntPtr second);

        public static void Refresh() {
            const int associationsChanged = 0x08000000;
            const uint idList = 0;
            SHChangeNotify(associationsChanged, idList, IntPtr.Zero, IntPtr.Zero);
        }
    }
}
'@
}

$verbs = [ordered]@{
    'Software\Classes\Directory\shell\ClearTTY.OpenHere' = '%1'
    'Software\Classes\Directory\Background\shell\ClearTTY.OpenHere' = '%V'
}
$registry = [Microsoft.Win32.Registry]::CurrentUser

if ($Remove) {
    foreach ($key in $verbs.Keys) {
        $registry.DeleteSubKeyTree($key, $false)
    }
    [ClearTTY.ExplorerMenu]::Refresh()
    Write-Output 'Removed Open with ClearTTY for this user.'
    return
}

$app = Get-Item -LiteralPath $Executable
if ($app -isnot [System.IO.FileInfo] -or $app.Name -ine 'cleartty.exe') {
    throw 'Select cleartty.exe from a package that contains the Explorer launcher.'
}
if (-not $PSBoundParameters.ContainsKey('Config')) {
    $Config = Join-Path $app.DirectoryName 'cleartty.ini'
}
$ini = Get-Item -LiteralPath $Config
if ($ini -isnot [System.IO.FileInfo]) {
    throw 'The ClearTTY configuration must be a file.'
}
$launcher = Get-Item -LiteralPath (Join-Path $app.DirectoryName 'cleartty-open.exe')
if ($launcher -isnot [System.IO.FileInfo]) {
    throw 'Select cleartty.exe from a package that contains the Explorer launcher.'
}

# Explorer looks up the executable by its literal name and expands placeholders
# in the arguments. The final dot keeps a root path's backslash from escaping
# the closing quote.
$iniPath = $ini.FullName.Replace('%', '%%')
foreach ($key in $verbs.Keys) {
    $verb = $registry.CreateSubKey($key)
    try {
        $verb.SetValue('', 'Open with ClearTTY')
        $verb.SetValue('Icon', ('"{0}",0' -f $app.FullName))
        if ($verbs[$key] -eq '%1') {
            $verb.SetValue('MultiSelectModel', 'Single')
        } else {
            $verb.DeleteValue('MultiSelectModel', $false)
        }
        $command = $verb.CreateSubKey('command')
        try {
            $command.SetValue('', ('"{0}" --config "{1}" --working-directory "{2}\."' -f $launcher.FullName, $iniPath, $verbs[$key]))
        } finally {
            $command.Dispose()
        }
    } finally {
        $verb.Dispose()
    }
}
[ClearTTY.ExplorerMenu]::Refresh()
Write-Output 'Registered Open with ClearTTY for this user.'
