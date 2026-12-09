<#
.SYNOPSIS
    Generate and pack texture.res for Office Engineer 2027.
#>
[CmdletBinding()]
param(
    [string]$ResourceOut = (Join-Path $PSScriptRoot '..\dist\texture.res'),
    [string]$Python = 'python'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$GameRoot = Resolve-Path (Join-Path $PSScriptRoot '..')
$textureDir = Join-Path $GameRoot 'assets\textures'
& $Python (Join-Path $GameRoot 'tools\GenerateTextures.py') $textureDir
if ($LASTEXITCODE -ne 0) { throw 'GenerateTextures.py failed' }
& $Python (Join-Path $GameRoot 'tools\PackResources.py') $ResourceOut texture $textureDir
if ($LASTEXITCODE -ne 0) { throw 'PackResources.py failed' }
Write-Host "texture.res: $ResourceOut"
