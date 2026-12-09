<#
.SYNOPSIS
    Compile Office Engineer 2027 HLSL shaders and pack shaders.res.

.DESCRIPTION
    Uses dxc.exe when available. On machines without the DirectX Shader
    Compiler, -AllowSourceFallback packs the HLSL sources instead so the
    resource pipeline can still be validated end to end.
#>
[CmdletBinding()]
param(
    [string]$Dxc = $env:DXC_PATH,
    [string]$OutputDir = (Join-Path $PSScriptRoot '..\build\shaders'),
    [string]$ResourceOut = (Join-Path $PSScriptRoot '..\dist\shaders.res'),
    [string]$Python = 'python',
    [switch]$AllowSourceFallback
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$GameRoot = Resolve-Path (Join-Path $PSScriptRoot '..')
$shaderDir = Join-Path $GameRoot 'assets\shaders'
New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null

function Find-Dxc {
    if ($Dxc -and (Test-Path $Dxc)) { return $Dxc }
    $onPath = Get-Command 'dxc.exe' -ErrorAction SilentlyContinue
    if ($onPath) { return $onPath.Source }
    foreach ($root in @('C:\Program Files\DirectXShaderCompiler\bin', 'C:\tools\dxc\bin', 'C:\tools\llvm\bin')) {
        $candidate = Join-Path $root 'dxc.exe'
        if (Test-Path $candidate) { return $candidate }
    }
    return $null
}

$dxcPath = Find-Dxc
$compiled = Join-Path $OutputDir 'compiled'
$sourceFallback = Join-Path $OutputDir 'source'
New-Item -ItemType Directory -Force -Path @($compiled, $sourceFallback) | Out-Null
Remove-Item -Force -ErrorAction SilentlyContinue -Path @((Join-Path $compiled '*'), (Join-Path $sourceFallback '*'))

if ($dxcPath) {
    foreach ($shader in Get-ChildItem $shaderDir -Filter '*.hlsl' | Sort-Object Name) {
        $profile = if ($shader.Name -like '*_vs.hlsl') { 'vs_6_6' } else { 'ps_6_6' }
        $out = Join-Path $compiled ([IO.Path]::GetFileNameWithoutExtension($shader.Name) + '.cso')
        Write-Host "dxc $($shader.Name) -> $profile"
        & $dxcPath -T $profile -E main -Fo $out $shader.FullName
        if ($LASTEXITCODE -ne 0) { throw "dxc failed for $($shader.Name)" }
    }
    $packRoot = $compiled
} elseif ($AllowSourceFallback) {
    Copy-Item (Join-Path $shaderDir '*.hlsl') $sourceFallback
    Write-Warning 'dxc.exe not found; packing HLSL sources as a fallback'
    $packRoot = $sourceFallback
} else {
    throw 'dxc.exe not found; install DirectX Shader Compiler or pass -AllowSourceFallback'
}

$packer = Join-Path $GameRoot 'tools\PackResources.py'
& $Python $packer $ResourceOut shader $packRoot
if ($LASTEXITCODE -ne 0) { throw 'PackResources.py failed' }
Write-Host "shaders.res: $ResourceOut"
