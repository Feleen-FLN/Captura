param([Parameter(Mandatory=$true)][ValidateSet('Install','Remove')][string]$Action)
$ErrorActionPreference = 'Stop'
$exe = Join-Path $PSScriptRoot 'build\captura.exe'
$link = Join-Path ([Environment]::GetFolderPath('Startup')) 'Captura.lnk'
$shell = New-Object -ComObject WScript.Shell
if ($Action -eq 'Install') {
    if (!(Test-Path -LiteralPath $exe)) { throw 'Build Captura first.' }
    if (Test-Path -LiteralPath $link) {
        if ($shell.CreateShortcut($link).TargetPath -ne $exe) { throw 'A different Captura shortcut already exists.' }
    }
    $shortcut = $shell.CreateShortcut($link)
    $shortcut.TargetPath = $exe
    $shortcut.WorkingDirectory = Split-Path -Parent $exe
    $shortcut.Save()
} elseif (Test-Path -LiteralPath $link) {
    if ($shell.CreateShortcut($link).TargetPath -ne $exe) { throw 'The shortcut belongs to a different application.' }
    Remove-Item -LiteralPath $link
}
