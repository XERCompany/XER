# Packs XER.FFmpeg.nupkg from a xer-ffmpeg dev zip layout.
# Usage: pwsh packaging/nuget/pack-nuget.ps1 -StageDir <dir-with-bin-lib-include> [-Version 7.1.1.1]
param(
    [Parameter(Mandatory = $true)][string]$StageDir,
    [string]$Version = '7.1.1.1',
    [string]$OutDir = 'out/nuget'
)
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Definition
$stage = Join-Path $here 'stage'
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
Copy-Item -Recurse $StageDir $stage
if (-not (Get-Command nuget -ErrorAction SilentlyContinue)) {
    throw 'nuget.exe not on PATH — install via "choco install nuget.commandline" or download from nuget.org'
}
New-Item -ItemType Directory -Force $OutDir | Out-Null
& nuget pack (Join-Path $here 'XER.FFmpeg.nuspec') -Version $Version -OutputDirectory $OutDir
