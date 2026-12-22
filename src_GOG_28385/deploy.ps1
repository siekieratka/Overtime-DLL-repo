# Installs Overtime into the game: runs the offline self-test against the installed Darkest.exe,
# then copies winmm.dll and (only if missing, or with -ResetConfig) overtime.ini next to it.
#   powershell -ExecutionPolicy Bypass -File deploy.ps1 -GameDir "<Darkest Dungeon folder>"
param(
    [Parameter(Mandatory = $true)][string]$GameDir,
    [switch]$ResetConfig
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$bin  = Join-Path $GameDir '_windows\win64'
$exe  = Join-Path $bin 'Darkest.exe'
$dll  = Join-Path $root 'build\winmm.dll'
$test = Join-Path $root 'build\test\winmm.dll'   # same code plus the self-test export

if (-not (Test-Path $dll) -or -not (Test-Path $test)) { throw "build\winmm.dll not found - run build.bat first." }
if (-not (Test-Path $exe)) { throw "Darkest.exe not found in $bin" }

& (Join-Path $root 'build\selftest.exe') $test $exe
if ($LASTEXITCODE -ne 0) { throw "Self-test failed - nothing was installed." }
Remove-Item (Join-Path $root 'build\overtime.log') -ErrorAction SilentlyContinue

Copy-Item $dll (Join-Path $bin 'winmm.dll') -Force
$ini = Join-Path $bin 'overtime.ini'
if ($ResetConfig -or -not (Test-Path $ini)) {
    Copy-Item (Join-Path $root 'config\overtime.ini') $ini -Force
    Write-Host "Installed winmm.dll and overtime.ini into $bin"
} else {
    Write-Host "Installed winmm.dll into $bin (existing overtime.ini kept)"
}
