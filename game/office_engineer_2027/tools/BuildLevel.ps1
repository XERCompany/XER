<#
.SYNOPSIS
    Build the Blender «Тихое море» level and compile vlevels.resmap.

.DESCRIPTION
    Runs Blender in background mode with build_quiet_sea_map.py. The Blender
    script enables bundled add-ons, builds the detailed ship interior, exports
    quiet_sea.json + quiet_sea.glb, then PackResources.py compiles them into
    dist\vlevels.resmap.
#>
[CmdletBinding()]
param(
    [string]$Blender = $env:BLENDER_PATH,
    [string]$OutputDir = (Join-Path $PSScriptRoot '..\build\levels'),
    [string]$ResourceOut = (Join-Path $PSScriptRoot '..\dist\vlevels.resmap'),
    [string]$Python = 'python'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Find-Blender {
    if ($Blender -and (Test-Path $Blender)) { return $Blender }
    $onPath = Get-Command 'blender.exe' -ErrorAction SilentlyContinue
    if ($onPath) { return $onPath.Source }
    foreach ($candidate in @(
        'C:\Program Files\Blender Foundation\Blender 4.5\blender.exe',
        'C:\Program Files\Blender Foundation\Blender 4.4\blender.exe',
        'C:\Program Files\Blender Foundation\Blender 4.3\blender.exe',
        'C:\tools\blender\blender.exe')) {
        if (Test-Path $candidate) { return $candidate }
    }
    throw 'blender.exe not found; install Blender or pass -Blender / set BLENDER_PATH'
}

$GameRoot = Resolve-Path (Join-Path $PSScriptRoot '..')
$blenderPath = Find-Blender
New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null
Remove-Item -Force -ErrorAction SilentlyContinue -Path (Join-Path $OutputDir '*')

$json = Join-Path $OutputDir 'quiet_sea.json'
$glb = Join-Path $OutputDir 'quiet_sea.glb'
$script = Join-Path $GameRoot 'blender\build_quiet_sea_map.py'
& $blenderPath --background --python $script -- --json $json --glb $glb
if ($LASTEXITCODE -ne 0) { throw 'Blender level build failed' }

& $Python (Join-Path $GameRoot 'tools\ValidateLevel.py') $json
if ($LASTEXITCODE -ne 0) { throw 'level validation failed' }

& $Python (Join-Path $GameRoot 'tools\PackResources.py') $ResourceOut level-map $OutputDir
if ($LASTEXITCODE -ne 0) { throw 'PackResources.py failed' }
Write-Host "vlevels.resmap: $ResourceOut"
