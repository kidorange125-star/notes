# Installs build\notes.exe for the current user and adds a Start Menu shortcut.
# Use -Desktop to also put a shortcut on the desktop, -Uninstall to remove both.
param([switch]$Desktop, [switch]$Uninstall)
$ErrorActionPreference = 'Stop'

$dest  = Join-Path $env:LOCALAPPDATA 'Programs\notes'
$start = Join-Path ([Environment]::GetFolderPath('Programs')) 'notes.lnk'
$desk  = Join-Path ([Environment]::GetFolderPath('Desktop')) 'notes.lnk'

Get-Process notes -ErrorAction SilentlyContinue |
    Where-Object { $_.Path -like "$dest*" } |
    ForEach-Object { $_.CloseMainWindow() | Out-Null; $_.WaitForExit(3000) | Out-Null }

if ($Uninstall) {
    Remove-Item $start, $desk -ErrorAction SilentlyContinue
    Remove-Item $dest -Recurse -ErrorAction SilentlyContinue
    Write-Host 'notes removed. Your notes are still in Documents\Notes.'
    return
}

$exe = Join-Path $PSScriptRoot 'build\notes.exe'
if (-not (Test-Path $exe)) { throw 'build\notes.exe not found - run build.cmd first.' }
New-Item -ItemType Directory -Force $dest | Out-Null
Copy-Item $exe $dest -Force

$sh = New-Object -ComObject WScript.Shell
$links = @($start)
if ($Desktop) { $links += $desk }
foreach ($path in $links) {
    $lnk = $sh.CreateShortcut($path)
    $lnk.TargetPath = Join-Path $dest 'notes.exe'
    $lnk.WorkingDirectory = $dest
    $lnk.Description = 'notes'
    $lnk.Save()
}
Write-Host "Installed to $dest"
